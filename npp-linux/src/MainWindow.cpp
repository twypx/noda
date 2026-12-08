#include "MainWindow.h"
#include "utils/ThemeManager.h"
#include "utils/PrintHelper.h"
#include "utils/ToolbarIcon.h"
#include "widgets/TitleBar.h"
#include <QStyleOption>
#include <QPainter>
#include <QVBoxLayout>
#include <QSizeGrip>
#include "StyleManager.h"
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QToolBar>
#include <QToolButton>
#include <QDir>
#include <QStatusBar>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QApplication>
#include <QClipboard>
#include <QPalette>
#include <QColor>
#include <QStyle>
#include <QStyleFactory>
#include <QDesktopServices>
#include <QUrl>
#include <QProcess>
#include <QDateTime>
#include <QInputDialog>
#include <QPrinter>
#include <QPrintDialog>
#include <QTimer>
#include <QSignalBlocker>
#include <QtConcurrent/QtConcurrentRun>
#include <vector>
#include "utils/CodeFormatter.h"
#include "utils/LocalizationManager.h"
#include "dialogs/StyleOverride.h"
#include "dialogs/ShortcutManager.h"
#include "dialogs/AboutDlg.h"
#include "dialogs/UpdateDialog.h"
#include "widgets/CompareWidget.h"
#include "utils/SingleInstance.h"

namespace {
// 状态栏 showMessage 是运行期文本，不走 QObject 属性翻译；显式按当前语言取词。
inline QString l10n(const QString& source) {
    return LocalizationManager::instance().translate(source);
}
} // namespace

namespace {
// 写盘期间临时解除对该路径的 inotify 监视，析构后恢复，避免自身保存触发“外部修改”假警报。
class WatchGuard {
public:
    WatchGuard(QFileSystemWatcher* w, const QString& path)
        : _w(w), _path(path), _removed(w && !path.isEmpty() && w->files().contains(path)) {
        if (_removed) _w->removePath(_path);
    }
    ~WatchGuard() { if (_removed && _w) _w->addPath(_path); }
    WatchGuard(const WatchGuard&) = delete;
    WatchGuard& operator=(const WatchGuard&) = delete;
private:
    QFileSystemWatcher* _w;
    QString _path;
    bool _removed;
};

// 将首选项里的 defaultEOL 文本映射为枚举。
LineEnding eolFromPref(const QString& s) {
    if (s.contains("CRLF") || s.contains("Windows")) return LineEnding::CRLF;
    if (s.contains("Macintosh") || s.contains("Mac") || s.compare("CR", Qt::CaseInsensitive) == 0) return LineEnding::CR;
    return LineEnding::LF;
}

// 新建文档的默认语言：兼容旧配置里的显示名（C++ / Shell），统一折算成 langs.model.xml 的 id。
QString defaultLanguageId(const QString& stored) {
    return QString::fromStdString(
        StyleManager::instance().resolveLanguageId(stored.toStdString()));
}

bool hasLocalUrl(const QMimeData* mime) {
    const QList<QUrl> urls = mime->urls();
    for (const QUrl& url : urls) {
        if (url.isLocalFile()) return true;
    }
    return false;
}

// 工具栏一项的声明：图标基名 + 中文提示 + 对应槽 + 快捷键（仅用于 tooltip 展示，
// 真正的 shortcut 仍由菜单项持有，避免同一按键被两个 QAction 抢注产生歧义）。
struct ToolEntry {
    const char* icon;   // 空串表示一个分隔符
    const char* text;
    void (MainWindow::*slot)();
    QKeySequence seq;
};
} // namespace

struct LanguageItem {
    QString id;
    QString displayName;
};

static const std::map<char, std::vector<LanguageItem>> s_languageGroups = {
    {'A', {{"actionscript", "ActionScript"}, {"ada", "Ada"}, {"asm", "Assembly"}, {"asn1", "ASN.1"}, {"asp", "ASP"}, {"autoit", "AutoIt"}}},
    {'B', {{"bash", "Bash / Shell"}, {"batch", "Batch (批处理)"}, {"baanc", "BaanC"}, {"blitzbasic", "BlitzBasic"}}},
    {'C', {{"c", "C"}, {"cpp", "C++"}, {"cs", "C#"}, {"cmake", "CMake"}, {"cobol", "COBOL"}, {"coffeescript", "CoffeeScript"}, {"css", "CSS"}, {"csound", "Csound"}}},
    {'D', {{"d", "D"}, {"diff", "Diff"}}},
    {'E', {{"erlang", "Erlang"}, {"escript", "ESCRIPT"}}},
    {'F', {{"forth", "Forth"}, {"fortran", "Fortran (free form)"}, {"fortran77", "Fortran (fixed form)"}, {"freebasic", "FreeBasic"}}},
    {'G', {{"go", "Go"}, {"gui4cli", "Gui4Cli"}}},
    {'H', {{"haskell", "Haskell"}, {"html", "HTML"}}},
    {'I', {{"ini", "INI file"}, {"inno", "Inno Setup"}, {"ihex", "Intel HEX"}}},
    {'J', {{"java", "Java"}, {"javascript.js", "JavaScript"}, {"json", "JSON"}, {"jsp", "JSP"}}},
    {'K', {{"kix", "KiXtart"}}},
    {'L', {{"latex", "LaTeX"}, {"lisp", "Lisp"}, {"lua", "Lua"}}},
    {'M', {{"makefile", "Makefile"}, {"markdown", "Markdown"}, {"matlab", "MATLAB"}}},
    {'N', {{"nsis", "NSIS"}, {"nim", "Nim"}}},
    {'O', {{"objc", "Objective-C"}, {"oscript", "OScript"}}},
    {'P', {{"pascal", "Pascal"}, {"perl", "Perl"}, {"php", "PHP"}, {"postscript", "PostScript"}, {"powershell", "PowerShell"}, {"props", "Properties"}, {"purebasic", "PureBasic"}, {"python", "Python"}}},
    {'R', {{"r", "R"}, {"rc", "Resource file (RC)"}, {"ruby", "Ruby"}, {"rust", "Rust"}}},
    {'S', {{"sql", "SQL"}, {"swift", "Swift"}, {"smalltalk", "Smalltalk"}, {"scheme", "Scheme"}}},
    {'T', {{"tcl", "TCL"}, {"tex", "TeX"}, {"toml", "TOML"}, {"typescript", "TypeScript"}}},
    {'V', {{"vb", "Visual Basic"}, {"verilog", "Verilog"}, {"vhdl", "VHDL"}}},
    {'X', {{"xml", "XML"}}},
    {'Y', {{"yaml", "YAML"}}}
};

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , _tabManager(new TabManager(this))
    , _findDialog(new FindReplaceDialog(this))
    , _fileWatcher(new QFileSystemWatcher(this))
{
    setAttribute(Qt::WA_StyledBackground, true);
#ifndef Q_OS_MACOS
    // 无边框窗口：标题栏由自绘 TitleBar 接管，因此深色/浅色下顶部颜色完全可控（不再跟随系统主题）。
    setWindowFlag(Qt::FramelessWindowHint, true);
    // 将菜单栏/工具栏/编辑区/状态栏整体内缩 1px，让 QMainWindow 的 1px 样式边框显露出来，
    // 否则子控件会铺满并遮盖边框，叠在其他窗口上时看不到程序边界。
    setContentsMargins(1, 1, 1, 1);
#endif
    // 编辑区由 ScintillaEditBase 自己接收拖放；主窗口覆盖标题栏/标签栏/工具栏/状态栏等其余区域。
    setAcceptDrops(true);
    switchCentralWidget(_tabManager);
    _tabManagerAlive = _tabManager;
    setWindowTitle(QStringLiteral("Noda"));
    resize(1080, 780);

    // 记住系统默认字体：首选项选“系统默认”时要能恢复，而不是把当前字体当成默认。
    _defaultUiFont = QApplication::font();
    loadPreferences();

    setupMenus();
    setupTitleBar();
    setupToolBar();
    setupStatusBar();
    connect(&LocalizationManager::instance(), &LocalizationManager::languageChanged,
            this, &MainWindow::refreshStatusBarText);
    setupFolderTree();
    loadRecentFiles();

    connect(_tabManager, &TabManager::activeEditorChanged, this, &MainWindow::onActiveEditorChanged);
    connect(_tabManager, &TabManager::hexViewToggled, this, [this](bool active) {
        if (_actViewHex) _actViewHex->setChecked(active);
    });
    // 上游 quitOnEmpty：延迟到事件循环再 close()，避免在 closeTab 的析构路径里销毁窗口。
    connect(_tabManager, &TabManager::quitOnEmptyRequested, this, [this]() {
        QTimer::singleShot(0, this, &QWidget::close);
    });
    // 标签文本变化（保存/另存/重命名/修改标记）时，同步窗口标题——任务栏悬停提示读的就是它。
    connect(_tabManager, &TabManager::tabTitleChanged, this, [this](int) {
        syncWindowTitle();
    });
    connect(_tabManager, &TabManager::editorCreated, this, [this](EditorView* ed) {
        applyPreferencesToEditor(ed);
        connect(ed, &ScintillaEditBase::uriDropped, this, [this](const QString& uri) {
            openDroppedUrl(QUrl(uri));
        });
        // 缓冲区一旦回到“已保存”状态，旧备份必须立刻作废：否则程序被强杀后，
        // session.xml 里记的 backupFilePath 会把旧内容盖回已经保存过的文件。
        // 保存、另存、重新载入、外部修改自动重载都会走 savePointChanged -> 这里。
        connect(ed, &EditorView::documentModified, this, [this, ed](bool modified) {
            if (!modified) dropBackup(ed);
        });
    });
    // 标签被销毁时删掉它的备份，不然 backup/ 下会留一堆没人引用的孤儿文件。
    connect(_tabManager, &TabManager::editorClosing, this, &MainWindow::dropBackup);
    // 双击标签栏空白处新建文档（上游 的同一手势）。走 onNewFile 而不是直接
    // createNewTab()，新建的文档才会带上首选项里的默认 EOL / 编码。
    connect(_tabManager, &TabManager::blankAreaActivated, this, &MainWindow::onNewFile);
    // 标签右键：TabManager 已经选中被点的标签，这里只负责弹出对应菜单。
    connect(_tabManager, &TabManager::tabContextMenuRequested,
            this, &MainWindow::showTabContextMenu);
    connect(_fileWatcher, &QFileSystemWatcher::fileChanged, this, &MainWindow::onFileChangedOnDisk);

    _backupTimer = new QTimer(this);
    connect(_backupTimer, &QTimer::timeout, this, &MainWindow::syncBackups);
    restartBackupTimer();

    // 上次会话有可恢复的内容就照原样恢复（含未保存文档），否则给一个空白标签。
    if (!restoreSession()) {
        auto* firstEd = _tabManager->createNewTab();
        if (firstEd) {
            firstEd->applyDefaultDocFormat(eolFromPref(_prefs.defaultEOL), _prefs.defaultEncoding.toStdString());
            firstEd->applyLanguage(defaultLanguageId(_prefs.defaultLanguage).toStdString());
        }
    }
    // 启动时 _prefs 已载入，旧值比较无法判断“尚未应用”，必须强制走一遍。
    applyPreferences(_prefs, true);
    reloadStyleOverrides();

    ThemeManager::applyTheme(_prefs.darkMode);

    if (_prefs.darkMode) {
        onToggleDarkMode(true);
    }

    // 所有菜单/工具栏 QAction 已建好，此时套用用户自定义快捷键。
    ShortcutManager::instance().applyTo(this);
}

void MainWindow::setupMenus() {
#ifdef Q_OS_MACOS
    menuBar()->setNativeMenuBar(true);
#else
    menuBar()->setNativeMenuBar(false);
#endif
    setupFileMenu();
    setupEditMenu();
    setupSearchMenu();
    setupViewMenu();
    setupEncodingMenu();
    setupLanguageMenu();
    setupSettingsMenu();
    setupHelpMenu();

#ifndef Q_OS_MACOS
