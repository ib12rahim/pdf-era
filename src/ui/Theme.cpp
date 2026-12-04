#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace era {

namespace {
Theme::Mode g_mode = Theme::Dark;

struct Pal {
    QColor chrome, hover, pressed, strip, canvas, text, muted, accent, accentStrong, border, input, icon;
};

Pal pal()
{
    if (g_mode == Theme::Dark)
        return { QColor(0x33, 0x33, 0x33), QColor(0x3f, 0x3f, 0x3f), QColor(0x4a, 0x4a, 0x4a),
                 QColor(0x42, 0x42, 0x42), QColor(0x42, 0x42, 0x42), QColor(0xe8, 0xe8, 0xe8),
                 QColor(0xa8, 0xa8, 0xa8), QColor(0xd3, 0xa0, 0xe8), QColor(0xa4, 0x5f, 0xd0),
                 QColor(0x50, 0x50, 0x50), QColor(0x24, 0x24, 0x24), QColor(0xe0, 0xe0, 0xe0) };
    return { QColor(0xff, 0xff, 0xff), QColor(0xee, 0xe8, 0xf5), QColor(0xe0, 0xd4, 0xee),
             QColor(0xf2, 0xf2, 0xf2), QColor(0xe4, 0xe4, 0xe4), QColor(0x22, 0x22, 0x22),
             QColor(0x66, 0x66, 0x66), QColor(0x8a, 0x3f, 0xd1), QColor(0x7a, 0x2f, 0xc4),
             QColor(0xd0, 0xd0, 0xd0), QColor(0xff, 0xff, 0xff), QColor(0x3a, 0x3a, 0x3a) };
}

QString hex(const QColor &c) { return c.name(QColor::HexRgb); }
} // namespace

Theme::Mode Theme::mode() { return g_mode; }
QColor Theme::chrome() { return pal().chrome; }
QColor Theme::chromeHover() { return pal().hover; }
QColor Theme::chromePressed() { return pal().pressed; }
QColor Theme::strip() { return pal().strip; }
QColor Theme::canvas() { return pal().canvas; }
QColor Theme::text() { return pal().text; }
QColor Theme::textMuted() { return pal().muted; }
QColor Theme::accent() { return pal().accent; }
QColor Theme::accentStrong() { return pal().accentStrong; }
QColor Theme::border() { return pal().border; }
QColor Theme::input() { return pal().input; }
QColor Theme::icon() { return pal().icon; }
QColor Theme::searchHighlight() { return QColor(255, 214, 0, 110); }
QColor Theme::activeSearchHighlight() { return QColor(255, 120, 0, 120); }
QColor Theme::textSelection() { return QColor(51, 136, 255, 90); }

void Theme::apply(Mode m)
{
    g_mode = m;
    const Pal p = pal();
    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette qp;
    qp.setColor(QPalette::Window, p.chrome);
    qp.setColor(QPalette::WindowText, p.text);
    qp.setColor(QPalette::Base, p.input);
    qp.setColor(QPalette::AlternateBase, p.strip);
    qp.setColor(QPalette::Text, p.text);
    qp.setColor(QPalette::Button, p.chrome);
    qp.setColor(QPalette::ButtonText, p.text);
    qp.setColor(QPalette::ToolTipBase, p.input);
    qp.setColor(QPalette::ToolTipText, p.text);
    qp.setColor(QPalette::Highlight, p.accentStrong);
    qp.setColor(QPalette::HighlightedText, Qt::white);
    qp.setColor(QPalette::PlaceholderText, p.muted);
    qp.setColor(QPalette::Mid, p.border);
    qp.setColor(QPalette::Dark, p.strip);
    qp.setColor(QPalette::Light, p.hover);
    qp.setColor(QPalette::Disabled, QPalette::Text, p.muted);
    qp.setColor(QPalette::Disabled, QPalette::ButtonText, p.muted);
    qp.setColor(QPalette::Disabled, QPalette::WindowText, p.muted);
    qp.setColor(QPalette::Link, p.accent);
    qApp->setPalette(qp);

    const QString css = QStringLiteral(R"(
QWidget { color: %TEXT%; font-family: "Segoe UI", "Noto Sans", sans-serif; font-size: 9pt; }
QMainWindow, QDialog { background: %CHROME%; }
QToolTip { background: %INPUT%; color: %TEXT%; border: 1px solid %BORDER%; padding: 4px; }
#RibbonTabBar { background: %CHROME%; }
#RibbonTabButton { background: transparent; border: none; padding: 4px 12px 6px 12px; font-weight: 600; font-size: 10pt; color: %TEXT%; }
#RibbonTabButton:hover { color: %ACCENT%; }
QToolButton#RibbonTabButton::menu-indicator { image: none; width: 0px; height: 0px; }
QToolButton#RibbonTabButton[popupMode="2"] { padding-right: 12px; }
#RibbonTabButton:checked { color: %ACCENT%; border-bottom: 2px solid %ACCENT%; }
#RibbonPanel { background: %CHROME%; border-bottom: 1px solid %BORDER%; }
#RibbonGroupSep { background: %BORDER%; }
#RibbonButton { background: transparent; border: 1px solid transparent; border-radius: 3px; padding: 2px 4px; color: %TEXT%; }
#RibbonButton:hover { background: %HOVER%; }
#RibbonButton:pressed, #RibbonButton:checked { background: %PRESSED%; }
#RibbonButton:disabled { color: %MUTED%; }
#QuickBar QToolButton { background: transparent; border: none; padding: 3px; border-radius: 3px; }
#QuickBar QToolButton:hover { background: %HOVER%; }
#TopSearch { background: %INPUT%; border: 1px solid %BORDER%; border-radius: 4px; padding: 3px 8px; min-width: 260px; }
#DocTabs::pane { border: none; background: %CANVAS%; }
#DocTabs QTabBar { background: %STRIP%; }
#DocTabs QTabBar::tab { background: %STRIP%; color: %TEXT%; padding: 6px 10px; min-width: 120px; max-width: 220px; border-right: 1px solid %CHROME%; }
#DocTabs QTabBar::tab:selected { background: %HOVER%; color: %ACCENT%; border-bottom: 2px solid %ACCENT%; }
#DocTabs QTabBar::tab:hover:!selected { background: %HOVER%; }
#DocTabs QTabBar::close-button { image: url(%CLOSEICON%); subcontrol-position: right; }
#DocTabs QTabBar::close-button:hover { background: %PRESSED%; border-radius: 2px; }
#SideBar { background: %STRIP%; border-right: 1px solid %CHROME%; }
#SideBar QToolButton { background: transparent; border: none; padding: 6px; border-radius: 3px; }
#SideBar QToolButton:hover { background: %HOVER%; }
#SideBar QToolButton:checked { background: %PRESSED%; border-left: 2px solid %ACCENT%; }
#PaneTitle { background: %CHROME%; font-weight: 600; padding: 6px 8px; border-bottom: 1px solid %BORDER%; }
QStatusBar { background: %CHROME%; border-top: 1px solid %BORDER%; }
QStatusBar QToolButton { background: transparent; border: none; padding: 2px; border-radius: 3px; }
QStatusBar QToolButton:hover { background: %HOVER%; }
QStatusBar QToolButton:checked { background: %PRESSED%; }
QLineEdit, QComboBox, QSpinBox { background: %INPUT%; border: 1px solid %BORDER%; border-radius: 3px; padding: 3px 6px; selection-background-color: %ACCENTSTRONG%; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: %ACCENT%; }
QComboBox QAbstractItemView { background: %INPUT%; border: 1px solid %BORDER%; selection-background-color: %PRESSED%; }
QPushButton { background: %HOVER%; border: 1px solid %BORDER%; border-radius: 3px; padding: 5px 14px; }
QPushButton:hover { border-color: %ACCENT%; }
QPushButton:default { background: %ACCENTSTRONG%; color: white; border-color: %ACCENTSTRONG%; }
QPushButton:disabled { color: %MUTED%; }
QTreeView, QListView, QTreeWidget, QListWidget, QTableView { background: %CHROME%; alternate-background-color: %STRIP%; border: none; outline: 0; }
QTreeView::item:hover, QListView::item:hover { background: %HOVER%; }
QTreeView::item:selected, QListView::item:selected { background: %PRESSED%; color: %TEXT%; }
QHeaderView::section { background: %CHROME%; border: none; border-bottom: 1px solid %BORDER%; padding: 4px; }
QScrollBar:vertical { background: %CHROME%; width: 12px; margin: 0; }
QScrollBar:horizontal { background: %CHROME%; height: 12px; margin: 0; }
QScrollBar::handle { background: %PRESSED%; border-radius: 5px; min-height: 30px; min-width: 30px; margin: 2px; }
QScrollBar::handle:hover { background: %MUTED%; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QMenu { background: %INPUT%; border: 1px solid %BORDER%; padding: 4px; }
QMenu::item { padding: 5px 24px 5px 24px; border-radius: 3px; }
QMenu::item:selected { background: %PRESSED%; }
QMenu::separator { height: 1px; background: %BORDER%; margin: 4px 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; }
QGroupBox { border: 1px solid %BORDER%; border-radius: 4px; margin-top: 14px; padding: 8px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: %ACCENT%; font-weight: 600; }
QProgressBar { background: %INPUT%; border: 1px solid %BORDER%; border-radius: 3px; text-align: center; height: 14px; }
QProgressBar::chunk { background: %ACCENTSTRONG%; border-radius: 2px; }
QSlider::groove:horizontal { height: 3px; background: %BORDER%; }
QSlider::handle:horizontal { background: %ACCENT%; width: 12px; height: 12px; margin: -5px 0; border-radius: 6px; }
QSplitter::handle { background: %CHROME%; }
#StartPage { background: %CANVAS%; }
#StartCard { background: %CHROME%; border-radius: 6px; }
#StartTitle { font-size: 20pt; font-weight: 300; color: %TEXT%; }
#RecentList { background: transparent; }
#RecentList::item { padding: 8px; border-radius: 4px; }
#BackstageMenu { background: %STRIP%; }
)");
    QString s = css;
    s.replace(QLatin1String("%TEXT%"), hex(p.text));
    s.replace(QLatin1String("%MUTED%"), hex(p.muted));
    s.replace(QLatin1String("%CHROME%"), hex(p.chrome));
    s.replace(QLatin1String("%HOVER%"), hex(p.hover));
    s.replace(QLatin1String("%PRESSED%"), hex(p.pressed));
    s.replace(QLatin1String("%STRIP%"), hex(p.strip));
    s.replace(QLatin1String("%CANVAS%"), hex(p.canvas));
    s.replace(QLatin1String("%ACCENTSTRONG%"), hex(p.accentStrong));
    s.replace(QLatin1String("%ACCENT%"), hex(p.accent));
    s.replace(QLatin1String("%BORDER%"), hex(p.border));
    s.replace(QLatin1String("%INPUT%"), hex(p.input));
    s.replace(QLatin1String("%CLOSEICON%"), g_mode == Theme::Dark ? QStringLiteral(":/icons/tab-close-dark.svg")
                                                                   : QStringLiteral(":/icons/tab-close-light.svg"));
    qApp->setStyleSheet(s);
}

} // namespace era
