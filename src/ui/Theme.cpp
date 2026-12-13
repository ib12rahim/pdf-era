#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace era {

namespace {
Theme::Mode g_mode = Theme::Dark;

// PDF-XChange Editor look. Dark values measured from its dark theme; light follows its light theme.
struct Pal {
    QColor title;       // title / quick access / ribbon tab row
    QColor ribbon;      // ribbon panel, side icon strip, status bar
    QColor pane;        // pane bodies, property grid
    QColor paneTitleA;  // pane title bar (top of gradient)
    QColor paneTitleB;  // pane title bar (bottom)
    QColor paneTitleText;
    QColor docBar;      // document tab bar
    QColor docTabA, docTabB, docTabText; // active document tab
    QColor canvas;      // around pages
    QColor text, muted;
    QColor hover, pressed;      // buttons
    QColor tabSel, tabSelText;  // selected ribbon tab
    QColor file, fileHover;     // File button
    QColor context, contextText;// contextual Format tab
    QColor accent;              // selection, focus, sliders (blue)
    QColor border, input, icon, groupCaption, separator;
};

Pal pal()
{
    if (g_mode == Theme::Dark)
        return {
            QColor(0x1c, 0x1c, 0x1c), QColor(0x37, 0x37, 0x37), QColor(0x2d, 0x2d, 0x2d),
            QColor(0x8e, 0x8e, 0x8e), QColor(0x7a, 0x7a, 0x7a), QColor(0x10, 0x10, 0x10),
            QColor(0x0a, 0x0a, 0x0a), QColor(0xb4, 0xb3, 0xb1), QColor(0x8c, 0x8b, 0x89), QColor(0x10, 0x10, 0x10),
            QColor(0x0a, 0x0a, 0x0a),
            QColor(0xe6, 0xe6, 0xe6), QColor(0x9c, 0x9c, 0x9c),
            QColor(0x4f, 0x4e, 0x4c), QColor(0x75, 0x72, 0x6f),
            QColor(0x44, 0x44, 0x44), QColor(0x8e, 0xc8, 0xff),
            QColor(0x80, 0x3a, 0x3a), QColor(0x9a, 0x46, 0x46),
            QColor(0x3c, 0x34, 0x14), QColor(0xf0, 0xe4, 0xb0),
            QColor(0x3a, 0x8e, 0xe6),
            QColor(0x4a, 0x4a, 0x4a), QColor(0x24, 0x24, 0x24), QColor(0xe6, 0xe6, 0xe6), QColor(0x8a, 0x8a, 0x8a),
            QColor(0x26, 0x26, 0x26),
        };
    return {
        QColor(0xe9, 0xe9, 0xe9), QColor(0xf7, 0xf7, 0xf7), QColor(0xff, 0xff, 0xff),
        QColor(0xe8, 0xe8, 0xe8), QColor(0xd6, 0xd6, 0xd6), QColor(0x1a, 0x1a, 0x1a),
        QColor(0xc8, 0xc8, 0xc8), QColor(0xff, 0xff, 0xff), QColor(0xf2, 0xf2, 0xf2), QColor(0x10, 0x10, 0x10),
        QColor(0x8c, 0x8c, 0x8c),
        QColor(0x1e, 0x1e, 0x1e), QColor(0x6a, 0x6a, 0x6a),
        QColor(0xdc, 0xe8, 0xf6), QColor(0xc2, 0xd8, 0xf2),
        QColor(0xf7, 0xf7, 0xf7), QColor(0x1f, 0x6f, 0xc5),
        QColor(0xb8, 0x3c, 0x34), QColor(0xcc, 0x4a, 0x41),
        QColor(0xf6, 0xe7, 0xa8), QColor(0x4a, 0x3c, 0x00),
        QColor(0x1f, 0x6f, 0xc5),
        QColor(0xc8, 0xc8, 0xc8), QColor(0xff, 0xff, 0xff), QColor(0x2a, 0x2a, 0x2a), QColor(0x70, 0x70, 0x70),
        QColor(0xd6, 0xd6, 0xd6),
    };
}

QString hex(const QColor &c) { return c.name(QColor::HexRgb); }
} // namespace

Theme::Mode Theme::mode() { return g_mode; }
QColor Theme::chrome() { return pal().ribbon; }
QColor Theme::chromeHover() { return pal().hover; }
QColor Theme::chromePressed() { return pal().pressed; }
QColor Theme::strip() { return pal().docBar; }
QColor Theme::canvas() { return pal().canvas; }
QColor Theme::text() { return pal().text; }
QColor Theme::textMuted() { return pal().muted; }
QColor Theme::accent() { return pal().accent; }
QColor Theme::accentStrong() { return pal().accent.darker(115); }
QColor Theme::border() { return pal().border; }
QColor Theme::input() { return pal().input; }
QColor Theme::icon() { return pal().icon; }
QColor Theme::pane() { return pal().pane; }
QColor Theme::title() { return pal().title; }
QColor Theme::searchHighlight() { return QColor(255, 214, 0, 110); }
QColor Theme::activeSearchHighlight() { return QColor(255, 120, 0, 120); }
QColor Theme::textSelection() { return QColor(51, 136, 255, 90); }

void Theme::apply(Mode m)
{
    g_mode = m;
    const Pal p = pal();
    qApp->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette qp;
    qp.setColor(QPalette::Window, p.ribbon);
    qp.setColor(QPalette::WindowText, p.text);
    qp.setColor(QPalette::Base, p.input);
    qp.setColor(QPalette::AlternateBase, p.pane);
    qp.setColor(QPalette::Text, p.text);
    qp.setColor(QPalette::Button, p.ribbon);
    qp.setColor(QPalette::ButtonText, p.text);
    qp.setColor(QPalette::ToolTipBase, p.input);
    qp.setColor(QPalette::ToolTipText, p.text);
    qp.setColor(QPalette::Highlight, p.accent);
    qp.setColor(QPalette::HighlightedText, Qt::white);
    qp.setColor(QPalette::PlaceholderText, p.muted);
    qp.setColor(QPalette::Mid, p.border);
    qp.setColor(QPalette::Dark, p.docBar);
    qp.setColor(QPalette::Light, p.hover);
    qp.setColor(QPalette::Disabled, QPalette::Text, p.muted);
    qp.setColor(QPalette::Disabled, QPalette::ButtonText, p.muted);
    qp.setColor(QPalette::Disabled, QPalette::WindowText, p.muted);
    qp.setColor(QPalette::Link, p.accent);
    qApp->setPalette(qp);

    const QString css = QStringLiteral(R"(
QWidget { color: %TEXT%; font-family: "Segoe UI", "Noto Sans", sans-serif; font-size: 9pt; }
QMainWindow, QDialog { background: %RIBBON%; }
QToolTip { background: %INPUT%; color: %TEXT%; border: 1px solid %BORDER%; padding: 4px; }

/* Title row (quick access) and ribbon tab row share the title colour */
#QuickBar { background: %TITLE%; }
#QuickBar QToolButton { background: transparent; border: none; padding: 2px; border-radius: 2px; }
#QuickBar QToolButton:hover { background: %HOVER%; }
#QuickTitle { color: %MUTED%; font-size: 9.5pt; }
#TopSearch { background: %PANE%; border: 1px solid %BORDER%; border-radius: 2px; padding: 2px 6px; min-width: 200px; max-width: 240px; color: %TEXT%; }
#RibbonTabBar { background: %TITLE%; }
#RibbonTabButton { background: transparent; border: none; border-top-left-radius: 3px; border-top-right-radius: 3px;
                   padding: 4px 10px 5px 10px; font-size: 9.5pt; color: %TEXT%; }
#RibbonTabButton:hover { background: %HOVER%; }
#RibbonTabButton:checked { background: %TABSEL%; color: %TABSELTEXT%; }
#RibbonFileButton { background: %FILE%; color: #ffffff; border: none; border-top-left-radius: 3px; border-top-right-radius: 3px;
                    padding: 4px 22px 5px 22px; font-size: 9.5pt; }
#RibbonFileButton:hover { background: %FILEHOVER%; }
QToolButton#RibbonFileButton::menu-indicator { image: none; width: 0px; }
#RibbonContextTab { background: %CONTEXT%; color: %CONTEXTTEXT%; border: none; border-top: 2px solid #d8b232;
                    padding: 4px 16px 5px 16px; font-size: 9.5pt; }
#RibbonContextTab:checked { color: %TABSELTEXT%; }
#RibbonFindButton { background: transparent; border: none; padding: 3px 6px; color: %TEXT%; }
#RibbonFindButton:hover { background: %HOVER%; }
#RibbonPanel { background: %RIBBON%; border-top: 1px solid %TABSEL%; border-bottom: 1px solid %SEPARATOR%; }
#RibbonGroupSep { background: %SEPARATOR%; }
#RibbonGroupCaption { color: %CAPTION%; font-size: 8.5pt; }
#RibbonButton { background: transparent; border: 1px solid transparent; border-radius: 2px; padding: 1px 3px; color: %TEXT%; text-align: left; }
#RibbonButton:hover { background: %HOVER%; }
#RibbonButton:pressed, #RibbonButton:checked { background: %PRESSED%; }
#RibbonButton:disabled { color: %MUTED%; }
QToolButton#RibbonButton::menu-indicator { subcontrol-position: right bottom; width: 6px; height: 6px; }
QToolButton#RibbonButton[popupMode="1"] { padding-right: 12px; }
QToolButton#RibbonButton::menu-button { border: none; background: transparent; width: 11px; }
QToolButton#RibbonButton::menu-button:hover { background: %PRESSED%; }

/* Document tabs: black bar, light active tab */
#DocTabs::pane { border: none; background: %CANVAS%; }
#DocTabs QTabBar { background: %DOCBAR%; }
#DocTabs QTabBar::tab { background: %DOCBAR%; color: %TEXT%; padding: 4px 8px; min-width: 110px; max-width: 230px; border: none; margin-right: 1px; }
#DocTabs QTabBar::tab:selected { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %DOCTABA%, stop:1 %DOCTABB%); color: %DOCTABTEXT%; }
#DocTabs QTabBar::tab:hover:!selected { background: %HOVER%; }
#DocTabs QTabBar::close-button { image: url(%CLOSEICON%); subcontrol-position: right; }
#DocTabs QTabBar::close-button:hover { background: %PRESSED%; border-radius: 2px; }
#DocTabCorner { background: %DOCBAR%; }
#DocTabCorner QToolButton { background: transparent; border: none; padding: 2px 6px; }
#DocTabCorner QToolButton:hover { background: %HOVER%; }

/* Side panes */
#SideBar { background: %RIBBON%; border-right: 1px solid %SEPARATOR%; }
#SideBar QToolButton { background: transparent; border: none; padding: 3px; border-radius: 2px; }
#SideBar QToolButton:hover { background: %HOVER%; }
#SideBar QToolButton:checked { background: %PRESSED%; }
#PaneHeader { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %PTA%, stop:1 %PTB%); }
#PaneHeader QLabel { color: %PTTEXT%; }
#PaneHeader QToolButton { background: transparent; border: none; color: %PTTEXT%; padding: 0 2px; }
#PaneTitle { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %PTA%, stop:1 %PTB%); color: %PTTEXT%; padding: 3px 6px; }
#PaneBody, #FormatPane, #PropertiesPane { background: %PANE%; }
QTabBar#PaneTabs { background: %RIBBON%; }
QTabBar#PaneTabs::tab { background: %RIBBON%; color: %TEXT%; padding: 3px 10px; border: none; margin-right: 1px; }
QTabBar#PaneTabs::tab:selected { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %PTA%, stop:1 %PTB%); color: %PTTEXT%; }
QTabBar#PaneTabs::close-button { image: url(%CLOSEICON%); subcontrol-position: right; }
QTabBar#PaneTabs::tab:hover:!selected { background: %HOVER%; }

/* Property grid */
#PropertyGrid { background: %PANE%; border: none; }
#PropertyGrid::item { padding: 2px 2px; border-bottom: 1px solid %SEPARATOR%; }
#PropertyGrid::item:selected { background: %HOVER%; color: %TEXT%; }

QStatusBar { background: %RIBBON%; border-top: 1px solid %SEPARATOR%; }
QStatusBar QToolButton { background: transparent; border: none; padding: 1px; border-radius: 2px; }
QStatusBar QToolButton:hover { background: %HOVER%; }
QStatusBar QToolButton:checked { background: %PRESSED%; }
QStatusBar QLineEdit, QStatusBar QComboBox { background: %PANE%; border: 1px solid %BORDER%; border-radius: 1px; padding: 1px 4px; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background: %INPUT%; border: 1px solid %BORDER%; border-radius: 2px; padding: 2px 5px; selection-background-color: %ACCENT%; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color: %ACCENT%; }
QComboBox QAbstractItemView { background: %INPUT%; border: 1px solid %BORDER%; selection-background-color: %ACCENT%; }
QPushButton { background: %RIBBON%; border: 1px solid %BORDER%; border-radius: 2px; padding: 4px 14px; }
QPushButton:hover { background: %HOVER%; }
QPushButton:default { border-color: %ACCENT%; }
QPushButton:disabled { color: %MUTED%; }
QTreeView, QListView, QTreeWidget, QListWidget, QTableView { background: %PANE%; alternate-background-color: %RIBBON%; border: none; outline: 0; }
QTreeView::item:hover, QListView::item:hover { background: %HOVER%; }
QTreeView::item:selected, QListView::item:selected { background: %PRESSED%; color: %TEXT%; }
QHeaderView::section { background: %RIBBON%; border: none; border-bottom: 1px solid %SEPARATOR%; padding: 3px; }
QScrollBar:vertical { background: %PANE%; width: 12px; margin: 0; }
QScrollBar:horizontal { background: %PANE%; height: 12px; margin: 0; }
QScrollBar::handle { background: %HOVER%; border-radius: 2px; min-height: 30px; min-width: 30px; margin: 2px; }
QScrollBar::handle:hover { background: %PRESSED%; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QMenu { background: %PANE%; border: 1px solid %BORDER%; padding: 3px; }
QMenu::item { padding: 4px 24px 4px 24px; }
QMenu::item:selected { background: %HOVER%; }
QMenu::separator { height: 1px; background: %BORDER%; margin: 3px 6px; }
QCheckBox::indicator, QRadioButton::indicator { width: 13px; height: 13px; }
QGroupBox { border: 1px solid %BORDER%; border-radius: 2px; margin-top: 14px; padding: 8px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; font-weight: 600; }
QProgressBar { background: %INPUT%; border: 1px solid %BORDER%; border-radius: 2px; text-align: center; height: 14px; }
QProgressBar::chunk { background: %ACCENT%; }
QSlider::groove:horizontal { height: 2px; background: %MUTED%; }
QSlider::handle:horizontal { background: %PANE%; border: 1px solid %MUTED%; width: 11px; height: 11px; margin: -6px 0; border-radius: 6px; }
QSplitter::handle { background: %RIBBON%; }
#StartPage { background: %PANE%; }
#StartCard { background: %RIBBON%; border-radius: 2px; }
#StartTitle { font-size: 18pt; font-weight: 300; color: %TEXT%; }
#RecentList { background: transparent; }
#RecentList::item { padding: 6px; }
#FindBar { background: %RIBBON%; }
)");
    QString s = css;
    auto put = [&s](const char *k, const QColor &c) { s.replace(QLatin1String(k), hex(c)); };
    put("%TEXT%", p.text);
    put("%MUTED%", p.muted);
    put("%TITLE%", p.title);
    put("%RIBBON%", p.ribbon);
    put("%PANE%", p.pane);
    put("%PTA%", p.paneTitleA);
    put("%PTB%", p.paneTitleB);
    put("%PTTEXT%", p.paneTitleText);
    put("%DOCBAR%", p.docBar);
    put("%DOCTABA%", p.docTabA);
    put("%DOCTABB%", p.docTabB);
    put("%DOCTABTEXT%", p.docTabText);
    put("%CANVAS%", p.canvas);
    put("%HOVER%", p.hover);
    put("%PRESSED%", p.pressed);
    put("%TABSELTEXT%", p.tabSelText);
    put("%TABSEL%", p.tabSel);
    put("%FILEHOVER%", p.fileHover);
    put("%FILE%", p.file);
    put("%CONTEXTTEXT%", p.contextText);
    put("%CONTEXT%", p.context);
    put("%ACCENT%", p.accent);
    put("%BORDER%", p.border);
    put("%INPUT%", p.input);
    put("%CAPTION%", p.groupCaption);
    put("%SEPARATOR%", p.separator);
    s.replace(QLatin1String("%CLOSEICON%"), g_mode == Theme::Dark ? QStringLiteral(":/icons/tab-close-dark.svg")
                                                                   : QStringLiteral(":/icons/tab-close-light.svg"));
    qApp->setStyleSheet(s);
}

} // namespace era
