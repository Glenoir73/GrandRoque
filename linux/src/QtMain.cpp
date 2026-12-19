// SPDX-License-Identifier: GPL-3.0-or-later
// QtMain.cpp — Échecs pour Linux (Qt 6) : fenêtre sans cadre, dessin QPainter
//
// Réalise la toile (ui::Canvas) et les services (ui::Host) de l'interface commune
// (desktop/ui/AppCore.cpp) : même mise en page et mêmes fonctions que la version Windows, y compris
// la barre de titre personnalisée (menus intégrés, boutons système). Le déplacement et le
// redimensionnement passent par le gestionnaire de fenêtres (startSystemMove / Resize),
// sous X11 comme sous Wayland.
#include <QApplication>
#include <QActionGroup>
#include <QClipboard>
#include <QCoreApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QIcon>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRadialGradient>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTemporaryFile>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <clocale>
#include <cstdlib>
#include <cmath>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

#include "../../desktop/ui/AppCore.h"
#include "../../desktop/ui/Lang.h"
#include "http_qt.h"
#include "langue_posix.h"

using namespace ui;

namespace {

constexpr float TITLE_H = 40;   // hauteur de la barre de titre dessinée par AppCore
constexpr int   EDGE = 6;       // bord de redimensionnement (fenêtre sans cadre)

QColor qc(ColorF c) { return QColor::fromRgbF(c.r, c.g, c.b, c.a); }
QRectF qr(const RectF& r) { return QRectF(r.left, r.top, r.right - r.left, r.bottom - r.top); }
QPointF qp(PointF p) { return QPointF(p.x, p.y); }
QString qs(const std::wstring& s) { return QString::fromStdWString(s); }

// ===========================================================================
// Toile QPainter
class QtCanvas : public Canvas {
public:
    QtCanvas() {
        uiFamily_ = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
        // Police de Windows si elle est installée, pour un rendu identique
        if (QFontDatabase::families().contains(QStringLiteral("Segoe UI"))) uiFamily_ = QStringLiteral("Segoe UI");
        for (const char* f : { "DejaVu Sans", "Noto Sans Symbols2", "Noto Sans Symbols" })
            if (QFontDatabase::families().contains(QString::fromLatin1(f))) { symbolFamily_ = QString::fromLatin1(f); break; }
        if (symbolFamily_.isEmpty()) symbolFamily_ = uiFamily_;
        emojiFamily_ = QFontDatabase::families().contains(QStringLiteral("Noto Color Emoji")) ? QStringLiteral("Noto Color Emoji") : uiFamily_;
    }
    void begin(QPainter* p) {
        p_ = p;
        p_->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        clips_ = 0;
    }
    void end() { while (clips_ > 0) popClip(); p_ = nullptr; }

    FontId font(float size, FontWeight weight, FontFamily family) override {
        const auto key = std::make_tuple(size, int(weight), int(family));
        auto it = ids_.find(key);
        if (it != ids_.end()) return it->second;
        QFont f(family == FontFamily::Symbol ? symbolFamily_ : family == FontFamily::Emoji ? emojiFamily_ : uiFamily_);
        f.setPixelSize(std::max(1, int(std::lround(size))));   // DIP = pixels logiques
        f.setWeight(weight == FontWeight::Bold ? QFont::Bold : weight == FontWeight::SemiBold ? QFont::DemiBold : QFont::Normal);
        f.setHintingPreference(QFont::PreferVerticalHinting);
        fonts_.push_back(f);
        const FontId id = FontId(fonts_.size());
        ids_[key] = id;
        return id;
    }
    void clear(ColorF c) override { p_->fillRect(p_->window(), qc(c)); }
    void fillRect(const RectF& r, ColorF c) override { p_->fillRect(qr(r), qc(c)); }
    void strokeRect(const RectF& r, ColorF c, float w) override {
        p_->setPen(pen(c, w));
        p_->setBrush(Qt::NoBrush);
        p_->drawRect(qr(r));
    }
    void fillRoundRect(const RectF& r, float radius, ColorF c) override {
        p_->setPen(Qt::NoPen);
        p_->setBrush(qc(c));
        p_->drawRoundedRect(qr(r), radius, radius);
    }
    void strokeRoundRect(const RectF& r, float radius, ColorF c, float w) override {
        p_->setPen(pen(c, w));
        p_->setBrush(Qt::NoBrush);
        p_->drawRoundedRect(qr(r), radius, radius);
    }
    void fillEllipse(PointF c, float rx, float ry, ColorF col) override {
        p_->setPen(Qt::NoPen);
        p_->setBrush(qc(col));
        p_->drawEllipse(qp(c), rx, ry);
    }
    void strokeEllipse(PointF c, float rx, float ry, ColorF col, float w) override {
        p_->setPen(pen(col, w));
        p_->setBrush(Qt::NoBrush);
        p_->drawEllipse(qp(c), rx, ry);
    }
    void fillRadialDisc(PointF c, float r, PointF gc, float gr, ColorF c0, ColorF c1, float opacity) override {
        QRadialGradient g(qp(gc), gr);
        g.setColorAt(0, qc(c0));
        g.setColorAt(1, qc(c1));
        const qreal old = p_->opacity();
        p_->setOpacity(old * opacity);
        p_->setPen(Qt::NoPen);
        p_->setBrush(g);
        p_->drawEllipse(qp(c), r, r);
        p_->setOpacity(old);
    }
    void line(PointF a, PointF b, ColorF c, float w) override {
        p_->setPen(pen(c, w));
        p_->drawLine(qp(a), qp(b));
    }
    void polyline(const PointF* pts, int n, ColorF c, float w) override {
        QPolygonF poly;
        for (int i = 0; i < n; ++i) poly << qp(pts[i]);
        p_->setPen(pen(c, w));
        p_->setBrush(Qt::NoBrush);
        p_->drawPolyline(poly);
    }
    void text(const std::wstring& s, const RectF& r, FontId f, ColorF c, TextAlign align, ParaAlign palign, bool wrap,
              bool) override {
        if (s.empty() || f <= 0) return;
        p_->setFont(fonts_[size_t(f) - 1]);
        p_->setPen(qc(c));
        p_->drawText(qr(r), flags(align, palign, wrap), qs(s));
    }
    SizeF measure(const std::wstring& s, FontId f, float maxWidth, bool wrap) override {
        if (f <= 0) return SizeF{ 60, 20 };
        QFontMetricsF fm(fonts_[size_t(f) - 1]);
        if (!wrap) return SizeF{ float(fm.horizontalAdvance(qs(s))), float(fm.height()) };
        const QRectF b = fm.boundingRect(QRectF(0, 0, maxWidth, 100000), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, qs(s));
        return SizeF{ float(b.width()), float(b.height()) };
    }
    // Pièce : glyphe plein tracé une fois en chemin (taille de référence), puis mis à l'échelle
    void chessPiece(int type, PointF c, float em, ColorF fill, ColorF stroke, float strokeW, ColorF shadow,
                    float opacity) override {
        if (type < 0 || type >= 6) return;
        if (!piecesReady_) createPiecePaths();
        const QPainterPath& path = piecePath_[type];
        if (path.isEmpty()) return;
        const QRectF b = path.boundingRect();
        const qreal k = em / kPieceRef;
        p_->save();
        p_->translate(c.x, c.y);
        p_->scale(k, k);
        p_->translate(-b.center());
        auto op = [opacity](ColorF x) { x.a *= opacity; return qc(x); };
        // 1. ombre portée, 1 DIP plus bas ; 2. contour, SOUS le remplissage ; 3. remplissage
        if (shadow.a > 0) p_->fillPath(path.translated(0, 1.0 / k), op(shadow));
        QPen pen(op(stroke), strokeW / k);
        pen.setJoinStyle(Qt::RoundJoin);
        p_->strokePath(path, pen);
        p_->fillPath(path, op(fill));
        p_->restore();
    }

    void pushClip(const RectF& r) override {
        p_->save();
        p_->setClipRect(qr(r), Qt::IntersectClip);
        ++clips_;
    }
    void pushRoundClip(const RectF& r, float radius) override {
        p_->save();
        QPainterPath path;
        path.addRoundedRect(qr(r), radius, radius);
        p_->setClipPath(path, Qt::IntersectClip);
        ++clips_;
    }
    void popClip() override {
        if (clips_ <= 0) return;
        p_->restore();
        --clips_;
    }

private:
    // Trait plat, comme Direct2D
    static QPen pen(ColorF c, float w) {
        QPen p(qc(c), w);
        p.setCapStyle(Qt::FlatCap);
        p.setJoinStyle(Qt::MiterJoin);
        return p;
    }
    static int flags(TextAlign a, ParaAlign pa, bool wrap) {
        int f = Qt::TextDontClip;   // comme DirectWrite : le texte n'est pas rogné
        f |= a == TextAlign::Center ? Qt::AlignHCenter : a == TextAlign::Trailing ? Qt::AlignRight : Qt::AlignLeft;
        f |= pa == ParaAlign::Near ? Qt::AlignTop : pa == ParaAlign::Far ? Qt::AlignBottom : Qt::AlignVCenter;
        f |= wrap ? Qt::TextWordWrap : Qt::TextSingleLine;
        return f;
    }

    // Première police installée qui contient les pièces d'échecs (du plus répandu au plus rare)
    static constexpr qreal kPieceRef = 100.0;
    void createPiecePaths() {
        piecesReady_ = true;
        static const char32_t cps[6] = { 0x265F, 0x265E, 0x265D, 0x265C, 0x265B, 0x265A };
        QString family;
        for (const char* f : { "DejaVu Sans", "Noto Sans Symbols 2", "Noto Sans Symbols2", "FreeSerif", "Symbola",
                               "Segoe UI Symbol" }) {
            const QString name = QString::fromLatin1(f);
            if (!QFontDatabase::families().contains(name, Qt::CaseInsensitive)) continue;
            QFont probe(name);
            probe.setPixelSize(int(kPieceRef));
            if (QFontMetricsF(probe).inFontUcs4(cps[5])) { family = name; break; }
        }
        QFont font(family.isEmpty() ? uiFamily_ : family);
        font.setPixelSize(int(kPieceRef));
        for (int t = 0; t < 6; ++t) {
            QPainterPath path;
            path.addText(0, 0, font, QString::fromUcs4(&cps[t], 1));
            piecePath_[t] = path;
        }
    }
    bool piecesReady_ = false;
    QPainterPath piecePath_[6];

    QPainter* p_ = nullptr;
    int clips_ = 0;
    QString uiFamily_, symbolFamily_, emojiFamily_;
    std::vector<QFont> fonts_;
    std::map<std::tuple<float, int, int>, FontId> ids_;
};

// ===========================================================================
// Fenêtre et services
class EchecsWindow : public QWidget, public Host {
public:
    EchecsWindow() {
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        setWindowTitle(QStringLiteral("Échecs"));
        setWindowIcon(QIcon(QStringLiteral(":/echecs.png")));
        setMouseTracking(true);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(780, 620);
        findSoundPlayer();
        app_ = std::make_unique<AppCore>(*this, canvas_);
        restoreGeometryFromConfig();
    }

    void startApp() { app_->start(); }

    // --- Host
    SizeF clientSize() const override { return SizeF{ float(width()), float(height()) }; }
    void invalidate() override { update(); }
    void setTimer(int id, int ms) override {
        QTimer*& t = timers_[id];
        if (!t) {
            t = new QTimer(this);
            QObject::connect(t, &QTimer::timeout, this, [this, id] { if (app_) app_->timer(id); });
        }
        t->start(ms);
    }
    void killTimer(int id) override {
        auto it = timers_.find(id);
        if (it != timers_.end() && it->second) it->second->stop();
    }
    void post(std::function<void()> f) override {
        QMetaObject::invokeMethod(this, [this, f = std::move(f)] { if (app_) f(); }, Qt::QueuedConnection);
    }
    unsigned popupMenu(const std::vector<MenuItem>& items, float x, float y) override {
        QMenu menu(this);
        menu.setStyleSheet(menuStyle());
        fillMenu(&menu, items);
        QAction* a = menu.exec(mapToGlobal(QPoint(int(std::lround(x)), int(std::lround(y)))));
        update();
        return a ? a->data().toUInt() : 0;
    }
    std::wstring clipboardText() override { return QGuiApplication::clipboard()->text().left(4096).toStdWString(); }
    void setClipboardText(const std::wstring& s) override { QGuiApplication::clipboard()->setText(qs(s)); }
    void beep(bool) override { QApplication::beep(); }
    void playSound(const std::vector<uint8_t>& wav) override {
        if (player_.isEmpty() || wav.empty()) return;
        // Chaque son (déplacement, prise) est écrit une fois dans un fichier temporaire
        auto& file = soundFiles_[wav.data()];
        if (!file) {
            file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/echecs-XXXXXX.wav"));
            if (!file->open()) { file.reset(); return; }
            file->write(reinterpret_cast<const char*>(wav.data()), qint64(wav.size()));
            file->flush();
        }
        QStringList args = playerArgs_;
        args << file->fileName();
        QProcess::startDetached(player_, args);
    }
    bool systemDarkMode() const override {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        const Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
        if (cs != Qt::ColorScheme::Unknown) return cs == Qt::ColorScheme::Dark;
#endif
        if (gnomeDark_ >= 0) return gnomeDark_ == 1;
        return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
    }
    void themeChanged(bool dark) override { dark_ = dark; }
    bool isActive() const override { return isActiveWindow(); }
    bool isMaximized() const override { return QWidget::isMaximized(); }
    void minimize() override { showMinimized(); }
    void toggleMaximize() override {
        if (app_ && app_->miniMode()) { app_->toggleMini(); return; }   // double-clic sur la barre du mode mini
        if (QWidget::isMaximized()) showNormal(); else showMaximized();
    }
    // Mode mini : petite fenêtre toujours au premier plan, en bas à droite de l'écran la
    // première fois, puis là où on l'a laissée (pour la session).
    void setMiniMode(bool on) override {
        if (on) {
            normalGeom_ = saveGeometry();
            if (QWidget::isMaximized() || isFullScreen()) showNormal();
            setMinimumSize(220, 250);
            setWindowFlag(Qt::WindowStaysOnTopHint, true);     // recrée la fenêtre : show() plus bas
            if (miniGeom_.isValid()) {
                setGeometry(miniGeom_);
            } else {
                const QRect dispo = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 800);
                const int w = 340, h = 370;
                setGeometry(dispo.right() - w - 24, dispo.bottom() - h - 24, w, h);
            }
        } else {
            miniGeom_ = geometry();
            setWindowFlag(Qt::WindowStaysOnTopHint, false);
            setMinimumSize(780, 620);
            if (!restoreGeometry(normalGeom_)) resize(1280, 800);
        }
        miniOn_ = on;
        show();
        raise();
        activateWindow();
    }
    void close() override { QWidget::close(); }
    std::unique_ptr<online::Transport> makeTransport() override { return std::make_unique<TransportQt>(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        canvas_.begin(&p);
        app_->render();
        canvas_.end();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const QPointF pos = e->position();
        const Qt::Edges edges = edgesAt(pos);
        if (edges) setCursor(edgeCursor(edges));
        const CaptionHit h = app_->captionHit(float(pos.x()), float(pos.y()));
        if (h == CaptionHit::Client) {
            app_->setCaptionHover(CaptionHit::Client);
            app_->mouseMove(float(pos.x()), float(pos.y()));
            if (!edges) setCursor(app_->handCursor() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        } else {
            // Barre de titre : comme la zone non cliente de Windows
            app_->mouseLeave();
            app_->setCaptionHover(h == CaptionHit::Caption ? CaptionHit::Client : h);
            if (!edges) setCursor(Qt::ArrowCursor);
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const QPointF pos = e->position();
        if (const Qt::Edges edges = edgesAt(pos)) {
            if (windowHandle()) windowHandle()->startSystemResize(edges);
            return;
        }
        const CaptionHit h = app_->captionHit(float(pos.x()), float(pos.y()));
        switch (h) {
        case CaptionHit::Caption:
            if (windowHandle()) windowHandle()->startSystemMove();
            break;
        case CaptionHit::Minimize:
        case CaptionHit::Maximize:
        case CaptionHit::Close:
            pressed_ = h;
            app_->setCaptionPressed(h);
            break;
        default:
            app_->mouseDown(float(pos.x()), float(pos.y()));
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton || pressed_ == CaptionHit::Client) return;
        const CaptionHit h = app_->captionHit(float(e->position().x()), float(e->position().y()));
        const CaptionHit was = pressed_;
        pressed_ = CaptionHit::Client;
        app_->setCaptionPressed(CaptionHit::Client);
        if (h != was) return;
        if (h == CaptionHit::Minimize) minimize();
        else if (h == CaptionHit::Maximize) toggleMaximize();
        else if (h == CaptionHit::Close) close();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        const QPointF pos = e->position();
        if (e->button() == Qt::LeftButton && app_->captionHit(float(pos.x()), float(pos.y())) == CaptionHit::Caption) toggleMaximize();
        else mousePressEvent(e);
    }
    void leaveEvent(QEvent*) override {
        app_->mouseLeave();
        app_->setCaptionHover(CaptionHit::Client);
    }
    void wheelEvent(QWheelEvent* e) override { app_->wheel(float(e->angleDelta().y()) / 120.f); }
    void keyPressEvent(QKeyEvent* e) override {
        const Qt::KeyboardModifiers m = e->modifiers();
        const bool ctrl = m & Qt::ControlModifier, shift = m & Qt::ShiftModifier, alt = m & Qt::AltModifier;
        const int k = e->key();
        // Alt+lettre : menus (comme sous Windows) ; F10 ou Alt seul : premier menu
        if (alt && !ctrl) {
            // Lettres selon la langue (Partie/Game/Spiel…) : décidé par le cœur commun
            if (k >= Qt::Key_A && k <= Qt::Key_Z && app_->altKey(wchar_t(L'a' + (k - Qt::Key_A)))) return;
        }
        if (k == Qt::Key_F10) { app_->altMenu(0); return; }
        int code = 0;
        switch (k) {
        case Qt::Key_Escape: code = key::Escape; break;
        case Qt::Key_Return: case Qt::Key_Enter: code = key::Return; break;
        case Qt::Key_Tab: code = key::Tab; break;
        case Qt::Key_Backspace: code = key::Backspace; break;
        case Qt::Key_F1: code = key::F1; break;
        case Qt::Key_F2: code = key::F2; break;
        case Qt::Key_Comma: code = key::Comma; break;
        default:
            if (k >= Qt::Key_A && k <= Qt::Key_Z) code = 'A' + (k - Qt::Key_A);
        }
        if (code) app_->key(code, ctrl, shift);
        // Saisie de texte (pseudo, adresse) : mêmes caractères que WM_CHAR sous Windows
        if (k == Qt::Key_Tab) app_->character(L'\t');
        else if (k == Qt::Key_Backspace) app_->character(L'\b');
        else if (!ctrl && !alt) {
            for (wchar_t c : e->text().toStdWString()) if (c >= 32) app_->character(c);
        }
    }
    bool focusNextPrevChild(bool) override { return false;   /* Tab sert à changer de champ */ }
    void changeEvent(QEvent* e) override {
        if (e->type() == QEvent::ActivationChange || e->type() == QEvent::WindowStateChange) update();
        if (e->type() == QEvent::PaletteChange || e->type() == QEvent::ThemeChange) {
            if (app_) app_->systemThemeChanged();
        }
        QWidget::changeEvent(e);
    }
    void closeEvent(QCloseEvent* e) override {
        saveGeometryToConfig();
        if (app_) app_->shutdown();
        e->accept();
    }

private:
    Qt::Edges edgesAt(QPointF p) const {
        if (QWidget::isMaximized() || isFullScreen()) return {};
        Qt::Edges e;
        if (p.x() < EDGE) e |= Qt::LeftEdge;
        if (p.x() > width() - EDGE) e |= Qt::RightEdge;
        if (p.y() < EDGE) e |= Qt::TopEdge;
        if (p.y() > height() - EDGE) e |= Qt::BottomEdge;
        return e;
    }
    static Qt::CursorShape edgeCursor(Qt::Edges e) {
        if ((e & Qt::LeftEdge && e & Qt::TopEdge) || (e & Qt::RightEdge && e & Qt::BottomEdge)) return Qt::SizeFDiagCursor;
        if ((e & Qt::RightEdge && e & Qt::TopEdge) || (e & Qt::LeftEdge && e & Qt::BottomEdge)) return Qt::SizeBDiagCursor;
        if (e & (Qt::LeftEdge | Qt::RightEdge)) return Qt::SizeHorCursor;
        return Qt::SizeVerCursor;
    }
    void fillMenu(QMenu* menu, const std::vector<MenuItem>& items) {
        QActionGroup* group = nullptr;
        for (const MenuItem& it : items) {
            if (!it.sub.empty()) {
                QMenu* sub = menu->addMenu(qs(it.label));
                fillMenu(sub, it.sub);
            } else if (it.id == 0 && it.label.empty()) {
                menu->addSeparator();
                group = nullptr;
            } else {
                QAction* a = menu->addAction(qs(it.label));
                a->setData(it.id);
                a->setEnabled(it.enabled);
                if (it.checked || it.radio) { a->setCheckable(true); a->setChecked(it.checked); }
                if (it.radio) {
                    if (!group) { group = new QActionGroup(menu); group->setExclusive(true); }
                    group->addAction(a);
                }
            }
        }
    }
    // Menus au style de l'application (thème clair ou sombre, coins arrondis)
    QString menuStyle() const {
        const bool d = dark_;
        return QStringLiteral(
                   "QMenu { background: %1; color: %2; border: 1px solid %3; border-radius: 8px; padding: 4px; }"
                   "QMenu::item { padding: 6px 28px 6px 28px; border-radius: 4px; }"
                   "QMenu::item:selected { background: %4; }"
                   "QMenu::item:disabled { color: %5; }"
                   "QMenu::separator { height: 1px; background: %3; margin: 4px 8px; }")
            .arg(d ? "#2c2c2c" : "#f9f9f9", d ? "#ffffff" : "#1b1b1b", d ? "#454545" : "#d9d9d9",
                 d ? "#3d3d3d" : "#e9e9e9", d ? "#8a8a8a" : "#a0a0a0");
    }
    void findSoundPlayer() {
        for (const auto& [prog, args] : std::vector<std::pair<QString, QStringList>>{
                 { QStringLiteral("pw-play"), {} }, { QStringLiteral("paplay"), {} }, { QStringLiteral("aplay"), { QStringLiteral("-q") } } }) {
            const QString path = QStandardPaths::findExecutable(prog);
            if (!path.isEmpty()) { player_ = path; playerArgs_ = args; break; }
        }
        // Thème sombre de GNOME (Qt 6.4 ne connaît pas encore QStyleHints::colorScheme)
        const QString gs = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
        if (!gs.isEmpty()) {
            QProcess p;
            p.start(gs, { QStringLiteral("get"), QStringLiteral("org.gnome.desktop.interface"), QStringLiteral("color-scheme") });
            if (p.waitForFinished(1500)) {
                const QString out = QString::fromUtf8(p.readAllStandardOutput());
                if (out.contains(QStringLiteral("dark"))) gnomeDark_ = 1;
                else if (out.contains(QStringLiteral("light")) || out.contains(QStringLiteral("default"))) gnomeDark_ = 0;
            }
        }
    }
    static QString configPath() {
        QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
        if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
        return base + QStringLiteral("/QuidamTools/EchecsFenetre.conf");
    }
    void restoreGeometryFromConfig() {
        QSettings s(configPath(), QSettings::IniFormat);
        if (!restoreGeometry(s.value(QStringLiteral("geometrie")).toByteArray())) resize(1280, 800);
        if (s.value(QStringLiteral("maximisee"), false).toBool()) setWindowState(Qt::WindowMaximized);
    }
    void saveGeometryToConfig() {
        QSettings s(configPath(), QSettings::IniFormat);
        // Fermée en mode mini : c'est la géométrie de la fenêtre NORMALE qu'on retient.
        s.setValue(QStringLiteral("geometrie"), miniOn_ ? normalGeom_ : saveGeometry());
        s.setValue(QStringLiteral("maximisee"), QWidget::isMaximized());
    }

    QtCanvas canvas_;
    std::unique_ptr<AppCore> app_;
    std::map<int, QTimer*> timers_;
    CaptionHit pressed_ = CaptionHit::Client;
    bool dark_ = false;
    int gnomeDark_ = -1;
    QString player_;
    QStringList playerArgs_;
    std::map<const uint8_t*, std::unique_ptr<QTemporaryFile>> soundFiles_;
    bool       miniOn_ = false;
    QByteArray normalGeom_;
    QRect      miniGeom_;
};

// Intégration au bureau (Ubuntu / GNOME sous Wayland) : le compositeur ignore l'icône posée sur la
// fenêtre ; le dock et Alt+Tab prennent celle du fichier .desktop dont le nom correspond à
// l'identifiant de l'application (« echecs »). Si Échecs n'est pas installé (cmake --install,
// voir linux/README.md), on crée ~/.local/share/applications/echecs.desktop et son icône au
// premier lancement, et on les met à jour si l'exécutable a été déplacé. ECHECS_NO_DESKTOP=1 désactive.
void integrateDesktop() {
    if (qEnvironmentVariableIsSet("ECHECS_NO_DESKTOP")) return;
    const QString userApps = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation);
    const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (userApps.isEmpty() || dataHome.isEmpty()) return;
    const QString desktopPath = userApps + QStringLiteral("/echecs.desktop");

    // Lecture du fichier existant : n'écrase jamais une entrée écrite par cmake --install ou l'utilisateur
    QString existing;
    {
        QFile f(desktopPath);
        if (f.open(QIODevice::ReadOnly)) existing = QString::fromUtf8(f.readAll());
    }
    const bool ours = existing.contains(QStringLiteral("X-Echecs-Auto=true"));
    if (!existing.isEmpty() && !ours) return;

    // Installation système présente : elle suffit (et on retire notre entrée devenue inutile)
    for (const QString& dir : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)) {
        if (dir == userApps) continue;
        if (QFileInfo::exists(dir + QStringLiteral("/echecs.desktop"))) {
            if (ours) QFile::remove(desktopPath);
            return;
        }
    }

    // Icône (chemin absolu dans le .desktop : aucun cache de thème à rafraîchir)
    const QString iconDir = dataHome + QStringLiteral("/icons/hicolor/256x256/apps");
    const QString iconPath = iconDir + QStringLiteral("/echecs.png");
    if (!QFileInfo::exists(iconPath)) {
        QDir().mkpath(iconDir);
        QFile::copy(QStringLiteral(":/echecs.png"), iconPath);
        QFile::setPermissions(iconPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                            QFileDevice::ReadGroup | QFileDevice::ReadOther);
    }

    // Exec : chemin entre guillemets, avec l'échappement de la spécification freedesktop
    QString exe = QCoreApplication::applicationFilePath();
    exe.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""))
       .replace(QLatin1Char('`'), QStringLiteral("\\`")).replace(QLatin1Char('$'), QStringLiteral("\\$"));
    exe.replace(QLatin1Char('%'), QStringLiteral("%%"));
    const QString content =
        QStringLiteral("[Desktop Entry]\n"
                       "Type=Application\n"
                       "Name=Échecs\n"
                       "Name[en]=Chess\n"
                       "Name[de]=Schach\n"
                       "Name[it]=Scacchi\n"
                       "Name[es]=Ajedrez\n"
                       "Comment=Jeu d'échecs avec moteur intégré et jeu en ligne\n"
                       "Exec=\"%1\"\n"
                       "Icon=%2\n"
                       "Terminal=false\n"
                       "Categories=Game;BoardGame;\n"
                       "Keywords=chess;échecs;schach;scacchi;ajedrez;\n"
                       "StartupWMClass=echecs\n"
                       "X-Echecs-Auto=true\n").arg(exe, iconPath);
    if (content == existing) return;
    QDir().mkpath(userApps);
    QFile f(desktopPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(content.toUtf8());
}

}  // namespace

// Langue du système : même règle que gettext (LANGUAGE, LC_ALL, LC_MESSAGES, LANG ; « C » ignoré)
namespace ui {
Language detectSystemLanguagePlatform() {
    switch (poslang::choisir(std::getenv("LANGUAGE"), std::getenv("LC_ALL"), std::getenv("LC_MESSAGES"), std::getenv("LANG"))) {
    case Langue::FR: return Language::French;
    case Langue::DE: return Language::German;
    case Langue::IT: return Language::Italian;
    case Langue::ES: return Language::Spanish;
    default:         return Language::English;
    }
}
}  // namespace ui

int main(int argc, char** argv) {
    // « echecs » : WM_CLASS sous X11 et app_id sous Wayland, comme le fichier echecs.desktop
    QApplication::setApplicationName(QStringLiteral("echecs"));
    QApplication::setOrganizationName(QStringLiteral("QuidamTools"));
    QApplication::setApplicationDisplayName(QStringLiteral("Échecs"));
    QApplication::setDesktopFileName(QStringLiteral("echecs"));
    QApplication qapp(argc, argv);
    // Qt applique la locale du système (setlocale) : on garde le point décimal pour printf/strtod,
    // comme sous Windows (sinon « 1.5 » devient « 1,5 » en français de France). Le JSON du jeu en
    // ligne a son propre lecteur de nombres (core/net/json.cpp), insensible à la locale.
    std::setlocale(LC_NUMERIC, "C");
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/echecs.png")));  // X11, dialogues
    integrateDesktop();                                                    // Wayland : dock, Alt+Tab
    EchecsWindow w;
    w.show();
    w.startApp();
    return qapp.exec();
}
