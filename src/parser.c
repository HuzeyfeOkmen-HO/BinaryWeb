/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * This file is part of Binary Web Compiler (BWC).
 *
 * BWC is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BWC is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with BWC. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "bwc/parser.h"

#include "bwc/buffer.h"
#include "bwc/ir.h"

#include <ctype.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define BWC_IDENTIFIER_MAX 63U

static_assert(BWC_IDENTIFIER_MAX >= 1U, "BWC_IDENTIFIER_MAX must be at least 1");

typedef struct {
    const char *source;
    size_t length;
    size_t position;
    size_t line;
    size_t column;
    const char *path;
    bool debug_enabled;
    bool saw_init;
    bool saw_finish;
    size_t statement_count;
    BwcBuffer *ir;
} Parser;

static void parser_error(const Parser *const parser, const char *const message)
{
    (void)fprintf(stderr, "%s:%zu:%zu: error: %s\n",
                  parser->path, parser->line, parser->column, message);
}

static bool at_end(const Parser *parser)
{
    return parser->position >= parser->length;
}

static void advance(Parser *const parser)
{
    if (at_end(parser)) {
        return;
    }
    const char current = parser->source[parser->position++];
    if (current == '\n') {
        parser->line++;
        parser->column = 1U;
    } else {
        parser->column++;
    }
}

static void skip_trivia(Parser *const parser)
{
    for (;;) {
        while (!at_end(parser) &&
               isspace((unsigned char)parser->source[parser->position]) != 0) {
            advance(parser);
        }
        if (parser->position + 1U < parser->length &&
            parser->source[parser->position] == '/' &&
            parser->source[parser->position + 1U] == '/') {
            while (!at_end(parser) && parser->source[parser->position] != '\n') {
                advance(parser);
            }
            continue;
        }
        return;
    }
}

static bool expect_character(Parser *const parser, const char expected)
{
    skip_trivia(parser);
    if (at_end(parser) || parser->source[parser->position] != expected) {
        char message[96];
        (void)snprintf(message, sizeof message, "expected '%c'", expected);
        parser_error(parser, message);
        return false;
    }
    advance(parser);
    return true;
}

static bool parse_identifier(Parser *const parser, char *const output, const size_t output_size)
{
    skip_trivia(parser);
    if (at_end(parser)) {
        parser_error(parser, "expected a statement");
        return false;
    }

    const unsigned char first = (unsigned char)parser->source[parser->position];
    if (isalpha(first) == 0 && first != '_') {
        parser_error(parser, "expected an identifier");
        return false;
    }

    size_t length = 0U;
    bool too_long = false;
    while (!at_end(parser)) {
        const unsigned char character = (unsigned char)parser->source[parser->position];
        if (isalnum(character) == 0 && character != '_') {
            break;
        }
        if (length + 1U < output_size) {
            output[length++] = (char)character;
        } else {
            too_long = true;
        }
        advance(parser);
    }
    output[length] = '\0';
    if (too_long) {
        parser_error(parser, "identifier is too long");
        return false;
    }
    return true;
}

static bool parse_empty_call(Parser *const parser)
{
    return expect_character(parser, '(') &&
           expect_character(parser, ')') &&
           expect_character(parser, ';');
}

static bool parse_string_call(Parser *const parser, BwcBuffer *const text)
{
    if (!expect_character(parser, '(')) {
        return false;
    }
    skip_trivia(parser);
    if (at_end(parser) || parser->source[parser->position] != '"') {
        parser_error(parser, "expected a quoted string argument");
        return false;
    }
    advance(parser);

    bool closed = false;
    while (!at_end(parser)) {
        char character = parser->source[parser->position];
        if (character == '"') {
            advance(parser);
            closed = true;
            break;
        }
        if (character == '\n' || character == '\r') {
            parser_error(parser, "literal newline in a string; use \\n instead");
            return false;
        }
        if (character == '\0') {
            parser_error(parser, "NUL bytes are not supported in source text");
            return false;
        }

        if (character == '\\') {
            advance(parser);
            if (at_end(parser)) {
                parser_error(parser, "unterminated escape sequence");
                return false;
            }
            const char escaped = parser->source[parser->position];
            advance(parser);
            switch (escaped) {
                case '\\': character = '\\'; break;
                case '"': character = '"'; break;
                case 'n': character = '\n'; break;
                case 'r': character = '\r'; break;
                case 't': character = '\t'; break;
                default:
                    parser_error(parser,
                        "unsupported escape sequence (valid escapes: backslash, quote, n, r, t)");
                    return false;
            }
        } else {
            advance(parser);
        }

        if (!bwc_buffer_append(text, &character, 1U)) {
            parser_error(parser, "out of memory while parsing string");
            return false;
        }
    }

    if (!closed) {
        parser_error(parser, "unterminated string literal");
        return false;
    }
    return expect_character(parser, ')') && expect_character(parser, ';');
}

static bool emit_opcode(Parser *const parser, const uint8_t opcode)
{
    if (bwc_buffer_append_u8(parser->ir, opcode)) {
        return true;
    }
    parser_error(parser, "out of memory while generating BWIR instructions");
    return false;
}

static bool emit_string_opcode(Parser *const parser, const uint8_t opcode, const BwcBuffer *const text)
{
    if (text->length > UINT32_MAX) {
        parser_error(parser, "string is too large for the BWIR format");
        return false;
    }
    if (!bwc_buffer_append_u8(parser->ir, opcode) ||
        !bwc_buffer_append_u32le(parser->ir, (uint32_t)text->length) ||
        !bwc_buffer_append(parser->ir, text->data, text->length)) {
        parser_error(parser, "out of memory while generating BWIR instructions");
        return false;
    }
    return true;
}

static bool parse_program(Parser *const parser)
{
    while (true) {
        skip_trivia(parser);
        if (at_end(parser)) {
            break;
        }

        char identifier[BWC_IDENTIFIER_MAX + 1U];
        if (!parse_identifier(parser, identifier, sizeof identifier)) {
            return false;
        }

        if (strcmp(identifier, "InitBW") == 0) {
            if (parser->statement_count != 0U) {
                parser_error(parser, "InitBW() must be the first statement");
                return false;
            }
            if (parser->saw_init) {
                parser_error(parser, "InitBW() may only be called once");
                return false;
            }
            if (!parse_empty_call(parser) || !emit_opcode(parser, BWC_IR_OP_INIT)) {
                return false;
            }
            parser->saw_init = true;
        } else if (strcmp(identifier, "FinishBW") == 0) {
            if (!parse_empty_call(parser)) {
                return false;
            }
            if (!parser->saw_init) {
                parser_error(parser, "FinishBW() requires InitBW() first");
                return false;
            }
            if (parser->saw_finish) {
                parser_error(parser, "FinishBW() may only be called once");
                return false;
            }
            if (!emit_opcode(parser, BWC_IR_OP_FINISH)) {
                return false;
            }
            parser->saw_finish = true;
        } else if (strcmp(identifier, "Console") == 0) {
            if (!expect_character(parser, '.')) {
                return false;
            }
            char method[BWC_IDENTIFIER_MAX + 1U];
            if (!parse_identifier(parser, method, sizeof method)) {
                return false;
            }
            if (strcmp(method, "Print") != 0 && strcmp(method, "Debug") != 0) {
                parser_error(parser, "unknown Console method; expected Print or Debug");
                return false;
            }

            BwcBuffer text = { 0 };
            if (!parse_string_call(parser, &text)) {
                bwc_buffer_free(&text);
                return false;
            }
            if (!parser->saw_init) {
                bwc_buffer_free(&text);
                parser_error(parser, "Console methods require InitBW() first");
                return false;
            }

            bool success = true;
            if (strcmp(method, "Print") == 0) {
                if (parser->saw_finish) {
                    parser_error(parser, "Console.Print cannot be used after FinishBW()");
                    success = false;
                } else {
                    success = emit_string_opcode(parser, BWC_IR_OP_PRINT, &text);
                }
            } else if (parser->debug_enabled) {
                success = emit_string_opcode(parser, BWC_IR_OP_DEBUG, &text);
            }
            bwc_buffer_free(&text);
            if (!success) {
                return false;
            }
        } else {
            char message[160];
            (void)snprintf(message, sizeof message, "unknown statement '%s'", identifier);
            parser_error(parser, message);
            return false;
        }
        parser->statement_count++;
    }

    if (!parser->saw_init) {
        parser_error(parser, "program is missing InitBW()");
        return false;
    }
    if (!parser->saw_finish) {
        parser_error(parser, "program is missing FinishBW()");
        return false;
    }
    return true;
}

bool bwc_parse_source(const char *path, const uint8_t *source, size_t source_length,
                      bool debug_enabled, BwcBuffer *ir_out)
{
    *ir_out = (BwcBuffer){ 0 };
    if (!bwc_ir_initialize(ir_out)) {
        (void)fprintf(stderr, "bwc: out of memory initializing BWIR\n");
        return false;
    }

    Parser parser = {
        .source = (const char *)source,
        .length = source_length,
        .position = 0U,
        .line = 1U,
        .column = 1U,
        .path = path,
        .debug_enabled = debug_enabled,
        .saw_init = false,
        .saw_finish = false,
        .statement_count = 0U,
        .ir = ir_out
    };

    if (!parse_program(&parser)) {
        bwc_buffer_free(ir_out);
        return false;
    }
    return true;
}
