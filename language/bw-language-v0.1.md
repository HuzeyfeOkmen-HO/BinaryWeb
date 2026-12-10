# BWA (Binary Web Assembly) — formerly BW Language (superseded)

> **Renamed:** This language is now **BWA (Binary Web Assembly)**, rewritten in Rust with x86_64 assembly in critical paths (ARM64 removed in 1.0.0). See `docs/BWA-LANGUAGE.md`. The 0.1 profile below is kept for historical reference.

This is the first proposed source profile for Binary Web sites. It is intentionally **not HTML/CSS/JavaScript**. Layout, appearance, content, and interaction are described in one typed source language.

```bw
site "Binary Web" {
  theme {
    background: "#070B14";
    surface: "#0C1422";
    foreground: "#F3F7FF";
    muted: "#AAB8CC";
    accent: "#48B8FF";
    font: "Inter";
  }

  page "/" {
    title "Binary Web — The Web, Recompiled.";
    section hero {
      eyebrow "A NEW FOUNDATION FOR THE WEB";
      heading "The Web, Recompiled.";
      text "A binary-native approach to building, delivering and executing web experiences.";
      button "Explore BW" -> "/architecture";
      button "Developer guide" -> "/developer";
    }
    section features {
      heading "Built from a different foundation.";
      card "Ahead-of-time compilation" {
        text "Compile BW source before execution.";
      }
      card "A shared binary representation" {
        text "A validated intermediate representation for tooling and targets.";
      }
      card "Security by design" {
        text "A sandbox is a design goal; it is not yet implemented.";
      }
    }
  }
}
```

## 0.1 limits

The initial compiler prototype recognizes `site`, `theme`, `page`, `section`, `title`, `eyebrow`, `heading`, `text`, `button`, and `card`. It validates syntax and emits a versioned BW site package with a compact instruction stream. This is not yet the complete future language: there is no type system, arbitrary expressions, loops, async I/O, full event system, accessibility checker, or native layout engine. Unknown statements must be rejected, not silently ignored.

`button "Label" -> "/route"` is declarative navigation, not arbitrary executable script. A future event model should use explicit capabilities and a sandbox.

## 1.0 transport note

In BinaryWeb 1.0.0, BWA programs are delivered over the E2EE streaming fileshare: ML-KEM handshake + AES-256-GCM session encryption over bwkm raw-IP transport (proto 253). The compiler and runtime are part of the Rust and C cores defined in `docs/ARCHITECTURE.md`.
