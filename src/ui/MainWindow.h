// PDF ERA - main window: ribbon, document tabs, side panes, search pane, status bar.
#pragma once

#include "../core/PdfDocument.h"
#include "../core/TextIndex.h"
#include "../core/OcrEngine.h"

#include <QMainWindow>
#include <QPointer>
#include <QFutureWatcher>
#include <atomic>
#include <memory>

class QTabWidget;
class QStackedWidget;
class QSplitter;
class QLineEdit;
class QComboBox;
class QSlider;
class QLabel;
class QProgressBar;
class QToolButton;
class QActionGroup;
class QListWidget;
class QTabBar;

namespace era {

class Ribbon;
class DocTab;
class PageView;
class BookmarksPane;
class ThumbnailsPane;
class LayersPane;
class AttachmentsPane;
class SearchPane;
class PropertiesPane;
class FormatControls;
class CommentsPane;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

public slots:
    bool openFile(const QString &path, int page = -1, double zoom = 0);
    void openFiles(const QStringList &paths);
    void restoreSession();

protected:
    void closeEvent(QCloseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void changeEvent(QEvent *) override;

private slots:
    void onOpen();
    void onSave();
    void onSaveAs();
    void onPrint();
    void onProperties();
    void onTabChanged(int index);
    void onTabClose(int index);
    void onZoomChanged(double z);
    void onPageChanged(int page);
    void onViewChanged();
    void onOcr();
    void onBatchOcr();
    void onSearchHit(const era::SearchHit &hit, const era::SearchOptions &opts);
    void toggleTheme();
    void showAbout();
    void showShortcuts();

private:
    void buildActions();
    void buildRibbon();
    void buildCentral();
    void buildStatusBar();
    void buildStartPage();
    void refreshStartPage();
    void setSidePane(int index); // -1 hides
    DocTab *currentTab() const;
    PageView *currentView() const;
    void updateActions();
    void addRecent(const QString &path);
    QStringList recentFiles() const;
    void startOcrJob(const QString &input, const OcrOptions &o, bool newFile, int reopenPage);
    void applyTheme(bool dark);
    bool confirmClose(int tabIndex);   // asks to save unsaved comments; false = cancel
    void updateTabTitle(DocTab *t);
    void showFormatPane(bool on);
    void buildCommentActions();
    void buildEditActions();
    QVector<int> askPages(const QString &title, bool *ok);
    void onInsertBlank();
    void onAreaPicked(PageView *v, int mode, int page, const QRectF &pageRect);
    QString recoveryDir() const;
    QString recoveryPathFor(const QString &docPath) const;
    void dropRecovery(const QString &docPath);
    void autosave();
    void checkRecovery();
    QAction *act(const QString &text, const QString &icon, const QKeySequence &ks = QKeySequence(),
                 const QString &tip = QString());

    Ribbon *m_ribbon = nullptr;
    QTabWidget *m_tabs = nullptr;
    QWidget *m_startPage = nullptr;
    QListWidget *m_recentList = nullptr;
    QStackedWidget *m_sideStack = nullptr;
    QTabBar *m_paneTabs = nullptr;
    QWidget *m_sideContainer = nullptr;
    QWidget *m_sideBar = nullptr;
    QVector<QToolButton *> m_sideButtons;
    QSplitter *m_splitter = nullptr;
    BookmarksPane *m_bookmarks = nullptr;
    ThumbnailsPane *m_thumbs = nullptr;
    LayersPane *m_layers = nullptr;
    AttachmentsPane *m_attachments = nullptr;
    SearchPane *m_search = nullptr;
    PropertiesPane *m_format = nullptr;
    FormatControls *m_formatCtl = nullptr;
    QAction *aFindTop = nullptr, *aSearchTop = nullptr;
    CommentsPane *m_comments = nullptr;
    QHash<QAction *, AnnotKind> m_commentActs;
    QAction *aSave = nullptr, *aUndo = nullptr, *aRedo = nullptr, *aKeepTool = nullptr, *aPaneComments = nullptr,
            *aPaneFormat = nullptr, *aSummarize = nullptr, *aDeleteComment = nullptr, *aGroup = nullptr,
            *aUngroup = nullptr, *aStamp = nullptr, *aCopyComments = nullptr, *aPasteComments = nullptr;
    QAction *aImportComments = nullptr, *aExportComments = nullptr, *aSummaryPdf = nullptr, *aFlatten = nullptr;
    QAction *aAddText = nullptr, *aAddImage = nullptr, *aEditText = nullptr, *aWhiteout = nullptr, *aCropTool = nullptr;
    QAction *aInsertBlank = nullptr, *aInsertFile = nullptr, *aDeletePages = nullptr, *aExtractPages = nullptr,
            *aRotPagesL = nullptr, *aRotPagesR = nullptr, *aMovePages = nullptr;
    QHash<QAction *, int> m_areaActs;
    QTimer *m_autosave = nullptr;
    QHash<PdfDocument *, int> m_autosavedRev;
    QLineEdit *m_topSearch = nullptr;
    QLabel *m_titleLabel = nullptr;

    // status bar
    QLineEdit *m_pageEdit = nullptr;
    QLabel *m_pageCount = nullptr;
    QComboBox *m_zoomCombo = nullptr;
    QSlider *m_zoomSlider = nullptr;
    QProgressBar *m_ocrProgress = nullptr;
    QToolButton *m_ocrCancel = nullptr;
    QLabel *m_ocrLabel = nullptr;
    QLabel *m_msgLabel = nullptr;

    // actions
    QAction *aOpen, *aSaveAs, *aPrint, *aProps, *aClose, *aExit;
    QAction *aHand, *aSelect, *aSnapshot, *aMarquee, *aLoupe;
    QAction *aZoomIn, *aZoomOut, *aFitPage, *aFitWidth, *aActual, *aRotL, *aRotR;
    QAction *aSingle, *aContinuous, *aFacing, *aContFacing;
    QAction *aFind, *aSearch, *aFolderSearch, *aOcr, *aBatchOcr;
    QAction *aFirst, *aPrev, *aNext, *aLast, *aGoTo;
    QAction *aPaneBookmarks, *aPanePages, *aPaneLayers, *aPaneAttach, *aPaneSearch;
    QAction *aTheme, *aFullScreen, *aAbout, *aShortcuts, *aCopy, *aSelectAll;
    QActionGroup *m_toolGroup = nullptr;
    QActionGroup *m_layoutGroup = nullptr;

    bool m_updatingZoom = false;
    std::shared_ptr<std::atomic<bool>> m_ocrCancelFlag;
    QFutureWatcher<OcrReport> m_ocrWatcher;
    QString m_ocrInput;
    bool m_ocrNewFile = true;
    bool m_ocrBatch = false;
    int m_ocrReopenPage = 0;
};

} // namespace era
