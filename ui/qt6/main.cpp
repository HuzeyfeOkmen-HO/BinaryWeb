#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>
#include <QWidget>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>

extern "C" {
#include <bw/browser.h>
}

class BrowserWindow final : public QMainWindow {
public:
    explicit BrowserWindow(QWidget *parent = nullptr) : QMainWindow(parent) {
        setWindowTitle("Binary Web Browser");
        resize(1180, 780);
        setAcceptDrops(true);

        auto *root = new QWidget;
        auto *layout = new QVBoxLayout(root);
        auto *chrome = new QHBoxLayout;
        auto *open = new QPushButton("Open");
        back_ = new QPushButton("Back");
        forward_ = new QPushButton("Forward");
        address_ = new QLineEdit;
        address_->setPlaceholderText("/route  or  /path/site.bwsite");
        auto *go = new QPushButton("Go");
        chrome->addWidget(open);
        chrome->addWidget(back_);
        chrome->addWidget(forward_);
        chrome->addWidget(address_, 1);
        chrome->addWidget(go);
        back_->setEnabled(false);
        forward_->setEnabled(false);

        auto *splitter = new QSplitter;
        page_list_ = new QWidget;
        page_list_layout_ = new QVBoxLayout(page_list_);
        page_list_layout_->addStretch();
        auto *side_scroll = new QScrollArea;
        side_scroll->setWidgetResizable(true);
        side_scroll->setWidget(page_list_);
        side_scroll->setMinimumWidth(200);

        content_host_ = new QWidget;
        content_layout_ = new QVBoxLayout(content_host_);
        content_layout_->addStretch();
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setWidget(content_host_);

        splitter->addWidget(side_scroll);
        splitter->addWidget(scroll);
        splitter->setStretchFactor(1, 1);

        status_ = new QLabel("No package loaded");
        status_->setWordWrap(true);
        layout->addLayout(chrome);
        layout->addWidget(splitter, 1);
        layout->addWidget(status_);
        setCentralWidget(root);

        connect(open, &QPushButton::clicked, this, &BrowserWindow::chooseFile);
        connect(back_, &QPushButton::clicked, this, [this] {
            if (site_ && bw_site_go_back(site_)) renderPage();
        });
        connect(forward_, &QPushButton::clicked, this, [this] {
            if (site_ && bw_site_go_forward(site_)) renderPage();
        });
        connect(go, &QPushButton::clicked, this, &BrowserWindow::goAddress);
        connect(address_, &QLineEdit::returnPressed, this, &BrowserWindow::goAddress);
        renderPage();
    }

    ~BrowserWindow() override { bw_site_close(site_); }

    void loadPackage(const QString &path) {
        char error[256];
        BwSite *site = bw_site_open(path.toUtf8().constData(), error, sizeof error);
        if (!site) {
            status_->setText(error);
            QMessageBox::warning(this, "Binary Web", error);
            return;
        }
        bw_site_close(site_);
        site_ = site;
        renderPage();
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
    }
    void dropEvent(QDropEvent *event) override {
        const auto urls = event->mimeData()->urls();
        if (!urls.isEmpty()) loadPackage(urls.first().toLocalFile());
    }

private:
    [[nodiscard]] static bool validColor(const char *s) {
        if (!s || s[0] != '#' || qstrlen(s) != 7) return false;
        for (int i = 1; i < 7; i++) {
            const char c = s[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                return false;
        }
        return true;
    }

    [[nodiscard]] QString colorOr(const char *value, const char *fallback) const {
        return validColor(value) ? QString::fromUtf8(value) : QString::fromUtf8(fallback);
    }

    void applyTheme() {
        const BwTheme *t = site_ ? bw_site_theme(site_) : nullptr;
        const QString bg = colorOr(t ? t->background : nullptr, "#070B14");
        const QString surface = colorOr(t ? t->surface : nullptr, "#0C1422");
        const QString fg = colorOr(t ? t->foreground : nullptr, "#F3F7FF");
        const QString muted = colorOr(t ? t->muted : nullptr, "#AAB8CC");
        const QString accent = colorOr(t ? t->accent : nullptr, "#48B8FF");
        setStyleSheet(QString("QMainWindow, QWidget { background: %1; color: %2; }"
                              "QLineEdit, QScrollArea, QPushButton { background: %3; color: %2; border: 1px solid %4; padding: 6px; }"
                              "QPushButton#bwButton { background: %4; color: %1; font-weight: 600; }")
                          .arg(bg, fg, surface, accent, muted));
        fg_ = fg;
        muted_ = muted;
        accent_ = accent;
        surface_ = surface;
    }

    [[nodiscard]] static QLabel *makeLabel(const QString &text, const QString &color, int size, bool bold) {
        auto *label = new QLabel(text);
        label->setWordWrap(true);
        QFont font = label->font();
        font.setPointSize(size);
        font.setBold(bold);
        label->setFont(font);
        label->setStyleSheet(QString("color: %1; background: transparent; border: none;").arg(color));
        return label;
    }

    void clearLayout(QLayout *layout, bool keepStretch) {
        while (QLayoutItem *item = layout->takeAt(0)) {
            if (QWidget *w = item->widget()) w->deleteLater();
            delete item;
        }
        if (keepStretch) {
            if (auto *box = qobject_cast<QBoxLayout *>(layout)) box->addStretch();
        }
    }

    void renderPage() {
        applyTheme();
        back_->setEnabled(site_ && bw_site_can_go_back(site_));
        forward_->setEnabled(site_ && bw_site_can_go_forward(site_));
        clearLayout(page_list_layout_, true);
        clearLayout(content_layout_, true);

        if (!site_) {
            address_->clear();
            content_layout_->insertWidget(0, makeLabel("Open a compiled .bwsite package to view it.", muted_, 14, false));
            status_->setText("No package loaded");
            setWindowTitle("Binary Web Browser");
            return;
        }

        address_->setText(QString::fromUtf8(bw_site_route(site_)));
        setWindowTitle(QString("%1 — Binary Web").arg(QString::fromUtf8(bw_site_title(site_))));

        for (size_t i = 0; i < bw_site_page_count(site_); i++) {
            const QString path = QString::fromUtf8(bw_site_page_path(site_, i));
            auto *row = new QPushButton(path);
            connect(row, &QPushButton::clicked, this, [this, path] {
                if (bw_site_navigate(site_, path.toUtf8().constData())) renderPage();
            });
            page_list_layout_->insertWidget(static_cast<int>(i), row);
        }

        int insert = 0;
        QWidget *buttonRow = nullptr;
        QHBoxLayout *buttonLayout = nullptr;
        const size_t n = bw_site_current_block_count(site_);
        for (size_t i = 0; i < n; i++) {
            const BwBlock block = bw_site_current_block(site_, i);
            if (block.kind != BW_BLOCK_BUTTON && buttonRow) {
                content_layout_->insertWidget(insert++, buttonRow);
                buttonRow = nullptr;
                buttonLayout = nullptr;
            }
            if (block.kind == BW_BLOCK_PAGE_TITLE) {
                content_layout_->insertWidget(insert++, makeLabel(block.text, fg_, 22, true));
            } else if (block.kind == BW_BLOCK_EYEBROW) {
                content_layout_->insertWidget(insert++, makeLabel(QString::fromUtf8(block.text).toUpper(), accent_, 11, true));
            } else if (block.kind == BW_BLOCK_HEADING) {
                content_layout_->insertWidget(insert++, makeLabel(block.text, accent_, 26, true));
            } else if (block.kind == BW_BLOCK_TEXT) {
                content_layout_->insertWidget(insert++, makeLabel(block.text, muted_, 14, false));
            } else if (block.kind == BW_BLOCK_CARD) {
                auto *card = new QWidget;
                card->setStyleSheet(QString("background: %1; border-radius: 12px; padding: 12px;").arg(surface_));
                auto *cardLayout = new QVBoxLayout(card);
                cardLayout->addWidget(makeLabel(block.text, fg_, 16, true));
                if (block.extra && block.extra[0])
                    cardLayout->addWidget(makeLabel(block.extra, muted_, 13, false));
                content_layout_->insertWidget(insert++, card);
            } else if (block.kind == BW_BLOCK_BUTTON) {
                if (!buttonRow) {
                    buttonRow = new QWidget;
                    buttonLayout = new QHBoxLayout(buttonRow);
                    buttonLayout->addStretch();
                }
                auto *btn = new QPushButton(QString::fromUtf8(block.text));
                btn->setObjectName("bwButton");
                const QString route = QString::fromUtf8(block.extra ? block.extra : "");
                connect(btn, &QPushButton::clicked, this, [this, route] {
                    if (!bw_site_navigate(site_, route.toUtf8().constData()))
                        status_->setText("No page for that route");
                    else
                        renderPage();
                });
                buttonLayout->insertWidget(buttonLayout->count() - 1, btn);
            }
        }
        if (buttonRow) content_layout_->insertWidget(insert++, buttonRow);

        status_->setText(QString("%1  ·  %2  ·  %3 bytes")
                             .arg(QString::fromUtf8(bw_site_package_path(site_)),
                                  QString::fromUtf8(bw_site_route(site_)))
                             .arg(bw_site_payload_size(site_)));
    }

    void chooseFile() {
        const QString path = QFileDialog::getOpenFileName(this, "Open Binary Web site", QString(),
                                                          "Binary Web site (*.bwsite)");
        if (!path.isEmpty()) loadPackage(path);
    }

    void goAddress() {
        const QString text = address_->text().trimmed();
        if (text.isEmpty()) return;
        if (text.endsWith(".bwsite") || QFile::exists(text)) {
            loadPackage(text);
            return;
        }
        if (text.startsWith("bw://")) {
            /* Convert bw://bw.binaryweb.com/path to HTTPS URL for demo */
            if (text.startsWith("bw://bw.binaryweb.com/")) {
                QString path = text.mid(21); /* Skip bw://bw.binaryweb.com/ */
                QString httpsUrl = QString("https://example.org/%1.bwsite").arg(path);
                QString outputPath = QString("bw-sites/%1.bwsite").arg(path);
                
                /* Use backend to fetch */
                QString cmd = QString("./build/bw-backend fetch %1 %2").arg(httpsUrl, outputPath);
                int result = system(cmd.toUtf8().constData());
                
                if (result == 0 && QFile::exists(outputPath)) {
                    loadPackage(outputPath);
                    return;
                }
                
                status_->setText("Failed to fetch from bw:// URI");
                return;
            }
            status_->setText("Unknown bw:// URI");
            return;
        }
        if (!site_) {
            status_->setText("Open a .bwsite package first");
            return;
        }
        if (!bw_site_navigate(site_, text.toUtf8().constData())) {
            status_->setText("No page for that route");
            return;
        }
        renderPage();
    }

    BwSite *site_ = nullptr;
    QPushButton *back_ = nullptr;
    QPushButton *forward_ = nullptr;
    QLineEdit *address_ = nullptr;
    QLabel *status_ = nullptr;
    QWidget *page_list_ = nullptr;
    QVBoxLayout *page_list_layout_ = nullptr;
    QWidget *content_host_ = nullptr;
    QVBoxLayout *content_layout_ = nullptr;
    QString fg_;
    QString muted_;
    QString accent_;
    QString surface_;
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    BrowserWindow window;
    if (argc > 1) window.loadPackage(QString::fromLocal8Bit(argv[1]));
    window.show();
    return app.exec();
}
