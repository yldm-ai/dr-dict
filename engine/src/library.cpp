#include "dr/library.h"
#include "dr/agent.h"
#include "dr/online.h"
#include "dr/text.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <sqlite3.h>
#include <stdexcept>
#include <unordered_set>
namespace dr
{
namespace
{
class Statement
{
  public:
    Statement(sqlite3 *db, const char *sql)
    {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK)
            throw std::runtime_error(std::string("索引数据库错误: ") + sqlite3_errmsg(db));
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    Statement &bind(int i, int64_t v)
    {
        sqlite3_bind_int64(stmt_, i, v);
        return *this;
    }
    Statement &bind(int i, std::string_view v)
    {
        sqlite3_bind_text(stmt_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        return *this;
    }
    bool step()
    {
        auto rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW)
            return true;
        if (rc != SQLITE_DONE)
            throw std::runtime_error(std::string("索引数据库错误: ") + sqlite3_errmsg(sqlite3_db_handle(stmt_)));
        return false;
    }
    void reset()
    {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }
    int64_t integer(int column) { return sqlite3_column_int64(stmt_, column); }
    std::string text(int column)
    {
        auto p = reinterpret_cast<const char *>(sqlite3_column_text(stmt_, column));
        return p ? std::string(p, sqlite3_column_bytes(stmt_, column)) : std::string();
    }

  private:
    sqlite3_stmt *stmt_ = nullptr;
};
void exec(sqlite3 *db, const char *sql)
{
    char *error = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &error) != SQLITE_OK)
    {
        std::string message = error ? error : "unknown";
        sqlite3_free(error);
        throw std::runtime_error("索引数据库错误: " + message);
    }
}
sqlite3 *open_database(const fs::path &path)
{
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK)
    {
        sqlite3_close(db);
        throw std::runtime_error("无法打开索引数据库");
    }
    sqlite3_busy_timeout(db, 15000);
    exec(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-32000;"
             "CREATE TABLE IF NOT EXISTS dicts(num INTEGER PRIMARY KEY, id TEXT UNIQUE NOT NULL);"
             "CREATE TABLE IF NOT EXISTS words(dict INTEGER NOT NULL, key TEXT NOT NULL, word TEXT NOT NULL,"
             " a INTEGER NOT NULL, b INTEGER NOT NULL);"
             "CREATE INDEX IF NOT EXISTS words_key ON words(key, dict);"
             "CREATE TABLE IF NOT EXISTS resources(dict INTEGER NOT NULL, key TEXT NOT NULL, volume INTEGER NOT NULL,"
             " a INTEGER NOT NULL, b INTEGER NOT NULL, PRIMARY KEY(dict, key)) WITHOUT ROWID;");
    return db;
}
struct Database
{
    sqlite3 *db;
    explicit Database(const fs::path &path) : db(open_database(path)) {}
    ~Database() { sqlite3_close(db); }
};
std::string make_id(const fs::path &path)
{
    uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : lower_text(utf8(path)))
    {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    char text[17];
    snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
    return text;
}
Json file_stamps(const std::vector<fs::path> &files)
{
    Json stamps = Json::array();
    for (auto &f : files)
    {
        std::error_code ec;
        auto size = fs::file_size(f, ec);
        auto time = fs::last_write_time(f, ec);
        stamps.push_back({{"path", utf8(f)},
                          {"size", ec ? 0 : size},
                          {"time", ec ? 0 : static_cast<int64_t>(time.time_since_epoch().count())}});
    }
    return stamps;
}
int64_t now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
std::string clean_resource_path(std::string path)
{
    auto cut = path.find_first_of("?#");
    if (cut != std::string::npos)
        path.resize(cut);
    path = url_decode(path);
    std::replace(path.begin(), path.end(), '\\', '/');
    while (path.starts_with("./"))
        path.erase(0, 2);
    while (!path.empty() && path.front() == '/')
        path.erase(path.begin());
    // Reject traversal outside the dictionary folder.
    size_t start = 0;
    while (start <= path.size())
    {
        auto end = path.find('/', start);
        auto part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part == "..")
            return {};
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return path;
}
} // namespace

std::string mime_type(const fs::path &path)
{
    static const std::map<std::string, std::string> types = {
        {".css", "text/css"},          {".js", "text/javascript"},   {".html", "text/html"},
        {".htm", "text/html"},         {".png", "image/png"},        {".jpg", "image/jpeg"},
        {".jpeg", "image/jpeg"},       {".gif", "image/gif"},        {".svg", "image/svg+xml"},
        {".webp", "image/webp"},       {".bmp", "image/bmp"},        {".ico", "image/x-icon"},
        {".mp3", "audio/mpeg"},        {".wav", "audio/wav"},        {".ogg", "audio/ogg"},
        {".oga", "audio/ogg"},         {".m4a", "audio/mp4"},        {".aac", "audio/aac"},
        {".opus", "audio/ogg"},        {".spx", "audio/ogg"},        {".mp4", "video/mp4"},
        {".webm", "video/webm"},       {".ttf", "font/ttf"},         {".otf", "font/otf"},
        {".woff", "font/woff"},        {".woff2", "font/woff2"},     {".json", "application/json"},
        {".txt", "text/plain"},        {".xml", "application/xml"},  {".pdf", "application/pdf"}};
    auto it = types.find(lower_ascii(path.extension().string()));
    return it == types.end() ? "application/octet-stream" : it->second;
}

std::vector<std::string> english_base_forms(const std::string &word)
{
    std::vector<std::string> out;
    auto w = lower_ascii(trim(word));
    if (w.size() < 3 || w.find_first_not_of("abcdefghijklmnopqrstuvwxyz'-") != std::string::npos)
        return out;
    auto add = [&](std::string s) {
        if (s.size() >= 2 && s != w && std::find(out.begin(), out.end(), s) == out.end())
            out.push_back(std::move(s));
    };
    auto cut = [&](size_t n) { return w.substr(0, w.size() - n); };
    auto ends = [&](const char *s) { return w.ends_with(s); };
    auto undouble = [&](const std::string &s) {
        if (s.size() >= 3 && s[s.size() - 1] == s[s.size() - 2] && std::string("aeiou").find(s.back()) == std::string::npos)
            add(s.substr(0, s.size() - 1));
    };
    if (ends("'s"))
        add(cut(2));
    if (ends("ies") || ends("ied"))
        add(cut(3) + "y");
    if (ends("iest"))
        add(cut(4) + "y");
    if (ends("ier"))
        add(cut(3) + "y");
    if (ends("ves"))
    {
        add(cut(3) + "f");
        add(cut(3) + "fe");
    }
    if (ends("es"))
        add(cut(2));
    if (ends("s") && !ends("ss"))
        add(cut(1));
    if (ends("ed"))
    {
        add(cut(1));
        add(cut(2));
        undouble(cut(2));
    }
    if (ends("ing"))
    {
        add(cut(3));
        add(cut(3) + "e");
        undouble(cut(3));
    }
    if (ends("est"))
    {
        add(cut(3));
        add(cut(2));
        undouble(cut(3));
    }
    if (ends("er"))
    {
        add(cut(2));
        add(cut(1));
        undouble(cut(2));
    }
    if (ends("ly"))
        add(cut(2));
    return out;
}

Library::Library(fs::path root) : root_(std::move(root))
{
    fs::create_directories(root_);
    db_ = open_database(root_ / "index.db");
}
Library::~Library()
{
    sqlite3_close(db_);
}

Json Library::default_settings()
{
    return {{"theme", "system"},
            {"shell", "mica"},
            {"invertArticles", true},
            {"articleWidth", "comfortable"},
            // Look Chinese queries up in their simplified and traditional writings as well.
            {"chineseConversion", false},
            {"chineseVariant", "t"},
            // Standard the 繁 button in an article header converts to unless another is picked there.
            {"traditionalVariant", "t"},
            // Dictionaries searched from the search box; empty means every enabled dictionary.
            {"scope", Json::array()},
            // Playback volume (0–1) for pronunciations, recorded or read aloud.
            {"volume", 0.22},
            // Appearance beyond the colour scheme ("theme"): custom background and accent colours
            // ("" uses the scheme's), and a background image copied into backgrounds/ with how
            // strongly it shows (0–1) and how much it is blurred (CSS px).
            {"backgroundColor", ""},
            {"accentColor", ""},
            {"backgroundImage", ""},
            {"backgroundOpacity", 0.35},
            {"backgroundBlur", 0},
            // Ctrl+C+C anywhere in Windows opens a lookup popup, sized as the user last left it (DIPs).
            {"scanPopup", true},
            {"popupWidth", 360},
            {"popupHeight", 420},
            // Page zoom of the window (Ctrl+wheel, Ctrl +/−/0), kept across restarts.
            {"zoom", 1.0},
            // Bilibili translates sentences and missing headwords without credentials by default.
            {"translateSentences", true},
            {"translationProvider", "bilibili"},
            {"bilibiliModel", BilibiliTranslate::default_model},
            // Wiktionary editions (dr/online.h wiki_sites) shown after the dictionaries.
            {"wiktionary", Json::array({"en"})},
            // AI 助查 through a local agent CLI (dr/agent.h). Off until the user turns it on: a
            // question sends the looked-up word, selected text and the conversation to the model
            // service the CLI uses. The top bar button can be hidden; the right-hand panel hides
            // itself when the pointer is elsewhere unless pinned.
            {"agentEnabled", false},
            {"agentButton", true},
            {"agentPinned", false},
            {"agent", "auto"},
            {"agentModels", {{"codex", ""}, {"claude", ""}, {"opencode", ""}}},
            {"agentEfforts", {{"codex", ""}, {"claude", ""}, {"opencode", ""}}},
            // Initial window size as a fraction of the current monitor (width 2/5, height 1/2).
            {"window", {{"widthRatio", 0.4}, {"heightRatio", 0.5}}}};
}
void Library::set_opencc_dir(const fs::path &dir)
{
    {
        std::lock_guard lock(mutex_);
        chinese_ = std::make_shared<ChineseVariants>(dir);
    }
    forget_cached(false);
}
bool Library::chinese_available()
{
    std::lock_guard lock(mutex_);
    return chinese_ && chinese_->available();
}
std::vector<std::string> Library::chinese_variants(const std::string &word)
{
    std::shared_ptr<ChineseVariants> chinese;
    {
        std::lock_guard lock(mutex_);
        chinese = chinese_;
    }
    if (!chinese || !has_han(word))
        return {};
    auto current = settings();
    if (!current.value("chineseConversion", false))
        return {};
    return chinese->expand(word, current.value("chineseVariant", std::string("t")));
}
std::optional<Library::FileStamp> Library::stamp(const fs::path &file)
{
    std::error_code ec;
    auto time = fs::last_write_time(file, ec);
    if (ec)
        return std::nullopt;
    auto size = fs::file_size(file, ec);
    if (ec)
        return std::nullopt;
    return FileStamp{static_cast<int64_t>(time.time_since_epoch().count()), size};
}

Json Library::settings()
{
    std::lock_guard lock(mutex_);
    const auto path = root_ / "settings.json";
    auto current = stamp(path);
    if (settings_ && current == settings_stamp_)
        return *settings_;
    auto result = default_settings();
    try
    {
        if (current)
        {
            auto saved = Json::parse(read_file(path));
            // The window size is not user-configurable; older files must not pin a stale size.
            // Numbers match any numeric default: JSON reads 12 back as unsigned, not as the int 0.
            for (auto &[key, value] : saved.items())
                if (key != "window" && result.contains(key) &&
                    (result[key].type() == value.type() || (result[key].is_number() && value.is_number())))
                    result[key] = value;
        }
    }
    catch (const std::exception &)
    {
    }
    if (result["translationProvider"] != "niutrans")
        result["translationProvider"] = "bilibili";
    result["bilibiliModel"] = BilibiliTranslate::normalize_model(result["bilibiliModel"].get<std::string>());
    settings_ = result;
    settings_stamp_ = current;
    return result;
}
void Library::store_settings(const Json &settings)
{
    const auto path = root_ / "settings.json";
    write_atomic(path, settings.dump(2));
    // Kept as written: two saves within the clock's resolution could leave the same stamp.
    settings_ = settings;
    settings_stamp_ = stamp(path);
}
Json Library::save_settings(const Json &patch)
{
    auto current = settings();
    static const std::set<std::string> shells = {"mica", "direct2d"}, widths = {"narrow", "comfortable", "wide"};
    if (patch.contains("theme") && patch["theme"].is_string() && valid_theme(patch["theme"]))
        current["theme"] = patch["theme"];
    const auto hex_color = [](const Json &value) {
        if (!value.is_string())
            return false;
        const auto &text = value.get_ref<const std::string &>();
        return text.empty() || (text.size() == 7 && text[0] == '#' &&
                                std::all_of(text.begin() + 1, text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }));
    };
    for (const char *key : {"backgroundColor", "accentColor"})
        if (patch.contains(key) && hex_color(patch[key]))
            current[key] = patch[key];
    if (patch.contains("backgroundOpacity") && patch["backgroundOpacity"].is_number())
        current["backgroundOpacity"] = std::clamp(patch["backgroundOpacity"].get<double>(), 0.0, 1.0);
    if (patch.contains("backgroundBlur") && patch["backgroundBlur"].is_number())
        current["backgroundBlur"] = std::clamp(patch["backgroundBlur"].get<int>(), 0, 40);
    // "backgroundImage" is set only by set_background_image / clear_background_image.
    if (patch.contains("scanPopup") && patch["scanPopup"].is_boolean())
        current["scanPopup"] = patch["scanPopup"];
    if (patch.contains("popupWidth") && patch["popupWidth"].is_number())
        current["popupWidth"] = std::clamp(patch["popupWidth"].get<int>(), 280, 1600);
    if (patch.contains("popupHeight") && patch["popupHeight"].is_number())
        current["popupHeight"] = std::clamp(patch["popupHeight"].get<int>(), 200, 1400);
    if (patch.contains("shell") && patch["shell"].is_string() && shells.count(patch["shell"]))
        current["shell"] = patch["shell"];
    if (patch.contains("articleWidth") && patch["articleWidth"].is_string() && widths.count(patch["articleWidth"]))
        current["articleWidth"] = patch["articleWidth"];
    if (patch.contains("invertArticles") && patch["invertArticles"].is_boolean())
        current["invertArticles"] = patch["invertArticles"];
    if (patch.contains("chineseConversion") && patch["chineseConversion"].is_boolean())
        current["chineseConversion"] = patch["chineseConversion"];
    if (patch.contains("chineseVariant") && patch["chineseVariant"].is_string() &&
        valid_chinese_variant(patch["chineseVariant"]))
        current["chineseVariant"] = patch["chineseVariant"];
    if (patch.contains("traditionalVariant") && patch["traditionalVariant"].is_string() &&
        valid_chinese_variant(patch["traditionalVariant"]) && patch["traditionalVariant"] != "all")
        current["traditionalVariant"] = patch["traditionalVariant"];
    if (patch.contains("volume") && patch["volume"].is_number())
        current["volume"] = std::clamp(patch["volume"].get<double>(), 0.0, 1.0);
    if (patch.contains("zoom") && patch["zoom"].is_number())
        current["zoom"] = std::clamp(patch["zoom"].get<double>(), 0.25, 5.0);
    if (patch.contains("translateSentences") && patch["translateSentences"].is_boolean())
        current["translateSentences"] = patch["translateSentences"];
    if (patch.contains("translationProvider") && patch["translationProvider"].is_string() &&
        (patch["translationProvider"] == "bilibili" || patch["translationProvider"] == "niutrans"))
        current["translationProvider"] = patch["translationProvider"];
    if (patch.contains("bilibiliModel") && patch["bilibiliModel"].is_string())
        current["bilibiliModel"] =
            BilibiliTranslate::normalize_model(patch["bilibiliModel"].get<std::string>());
    if (patch.contains("wiktionary") && patch["wiktionary"].is_array())
    {
        // Known editions only, each once, in the order of wiki_sites().
        Json sites = Json::array();
        for (const auto &site : wiki_sites())
            if (std::find(patch["wiktionary"].begin(), patch["wiktionary"].end(), site.id) != patch["wiktionary"].end())
                sites.push_back(site.id);
        current["wiktionary"] = sites;
    }
    for (const char *key : {"agentEnabled", "agentButton", "agentPinned"})
        if (patch.contains(key) && patch[key].is_boolean())
            current[key] = patch[key];
    if (patch.contains("agent") && patch["agent"].is_string() &&
        (patch["agent"] == "auto" || agent_kind(patch["agent"].get<std::string>())))
        current["agent"] = patch["agent"];
    // Per-CLI model and reasoning effort; names that could reach a command line unsafely are ignored.
    for (const auto &[key, validate] : {std::pair{"agentModels", &validate_agent_model}, std::pair{"agentEfforts", &validate_agent_effort}})
    {
        if (!patch.contains(key) || !patch[key].is_object())
            continue;
        if (!current[key].is_object())
            current[key] = default_settings()[key];
        for (const char *agent : {"codex", "claude", "opencode"})
            if (patch[key].contains(agent) && patch[key][agent].is_string())
                try
                {
                    validate(patch[key][agent].get<std::string>());
                    current[key][agent] = patch[key][agent];
                }
                catch (const std::exception &)
                {
                }
    }
    if (patch.contains("scope") && patch["scope"].is_array() && patch["scope"].size() <= 1000)
    {
        Json ids = Json::array();
        for (auto &id : patch["scope"])
            if (id.is_string() && id.get<std::string>().size() <= 64)
                ids.push_back(id);
        current["scope"] = ids;
    }
    std::lock_guard lock(mutex_);
    store_settings(current);
    return current;
}

bool valid_theme(const std::string &theme)
{
    static const std::set<std::string> themes = {"system", "light", "dark", "paper", "green", "gray", "night", "mocha"};
    return themes.count(theme) > 0;
}
std::string theme_mode(const std::string &theme)
{
    if (theme == "system")
        return "system";
    return theme == "dark" || theme == "night" || theme == "mocha" ? "dark" : "light";
}

namespace
{
const std::set<std::string> image_extensions = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp"};
} // namespace

Json Library::set_background_image(const fs::path &source)
{
    const auto ext = lower_ascii(utf8(source.extension()));
    if (!image_extensions.count(ext))
        throw std::runtime_error("不支持的图片格式，请选择 JPG、PNG、WebP、GIF 或 BMP 图片");
    std::error_code ec;
    const auto size = fs::file_size(source, ec);
    if (ec)
        throw std::runtime_error("无法读取这张图片");
    if (size > 50ull * 1024 * 1024)
        throw std::runtime_error("图片超过 50 MB，请换一张小一些的");
    // A copy, so the background survives the original being moved; a new name each time so the
    // page never shows a cached older image.
    const auto folder = root_ / "backgrounds";
    fs::create_directories(folder);
    const auto name = "background-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ext;
    fs::copy_file(source, folder / name, fs::copy_options::overwrite_existing);
    auto current = settings();
    const auto previous = current.value("backgroundImage", std::string());
    current["backgroundImage"] = name;
    {
        std::lock_guard lock(mutex_);
        store_settings(current);
    }
    if (!previous.empty() && previous != name)
        fs::remove(folder / previous, ec);
    return current;
}
Json Library::clear_background_image()
{
    auto current = settings();
    const auto previous = current.value("backgroundImage", std::string());
    current["backgroundImage"] = "";
    {
        std::lock_guard lock(mutex_);
        store_settings(current);
    }
    std::error_code ec;
    if (!previous.empty())
        fs::remove(root_ / "backgrounds" / path8(previous), ec);
    return current;
}
std::optional<Resource> Library::background_image(const std::string &name)
{
    // Only the current image, by its exact name: nothing else in the data folder is reachable.
    const auto current = settings().value("backgroundImage", std::string());
    if (current.empty() || name != current)
        return std::nullopt;
    const auto path = root_ / "backgrounds" / path8(current);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec))
        return std::nullopt;
    return Resource{mime_type(path), read_file(path)};
}

Json Library::history()
{
    std::lock_guard lock(mutex_);
    try
    {
        auto path = root_ / "history.json";
        if (fs::exists(path))
        {
            auto list = Json::parse(read_file(path));
            if (list.is_array())
                return list;
        }
    }
    catch (const std::exception &)
    {
    }
    return Json::array();
}
Json Library::remember(const std::string &word)
{
    auto w = trim(word);
    auto list = history();
    if (w.empty() || w.size() > 200)
        return list;
    Json next = Json::array({{{"word", w}, {"at", now_ms()}}});
    for (auto &item : list)
        if (item.is_object() && item.value("word", "") != w && next.size() < 200)
            next.push_back(item);
    std::lock_guard lock(mutex_);
    write_atomic(root_ / "history.json", next.dump());
    return next;
}
Json Library::favorites()
{
    std::lock_guard lock(mutex_);
    try
    {
        auto path = root_ / "favorites.json";
        if (fs::exists(path))
        {
            auto list = Json::parse(read_file(path));
            if (list.is_array())
                return list;
        }
    }
    catch (const std::exception &)
    {
    }
    return Json::array();
}
Json Library::toggle_favorite(const std::string &word)
{
    auto w = trim(word);
    auto list = favorites();
    if (w.empty() || w.size() > 200)
        return list;
    Json next = Json::array();
    bool removed = false;
    for (auto &item : list)
        if (item.is_object() && item.value("word", "") == w)
            removed = true;
        else
            next.push_back(item);
    // Newest first; a word already starred is unstarred.
    if (!removed)
        next.insert(next.begin(), Json{{"word", w}, {"at", now_ms()}});
    std::lock_guard lock(mutex_);
    write_atomic(root_ / "favorites.json", next.dump());
    return next;
}
Json Library::forget_word(const std::string &word)
{
    auto list = history();
    Json next = Json::array();
    for (auto &item : list)
        if (item.is_object() && item.value("word", "") != word)
            next.push_back(item);
    std::lock_guard lock(mutex_);
    write_atomic(root_ / "history.json", next.dump());
    return next;
}
Json Library::clear_history()
{
    std::lock_guard lock(mutex_);
    write_atomic(root_ / "history.json", "[]");
    return Json::array();
}

Json Library::load_entries()
{
    const auto path = root_ / "dictionaries.json";
    auto current = stamp(path);
    if (entries_ && current == entries_stamp_)
        return *entries_;
    Json result = Json::array();
    try
    {
        if (current)
        {
            auto data = Json::parse(read_file(path));
            if (data.is_object() && data.contains("dictionaries") && data["dictionaries"].is_array())
                result = data["dictionaries"];
        }
    }
    catch (const std::exception &)
    {
    }
    // Changed by someone else (another process with the same data folder): results may differ.
    if (entries_)
        forget_cached(true);
    entries_ = result;
    entries_stamp_ = current;
    return result;
}
void Library::save_entries(const Json &list)
{
    const auto path = root_ / "dictionaries.json";
    write_atomic(path, Json{{"version", 1}, {"dictionaries", list}}.dump(2));
    entries_ = list;
    entries_stamp_ = stamp(path);
    // Enabled, ordered, renamed, added or removed dictionaries change what lookups return.
    forget_cached(false);
}
void Library::forget_cached(bool resources)
{
    lookups_.clear();
    pages_.clear();
    if (resources)
        resources_.clear();
}
Json Library::load_sources()
{
    // Removed dictionaries are kept as entries marked "removed" in dictionaries.json; an older
    // "excluded" id list here is ignored and dropped on the next save.
    Json sources = {{"folders", Json::array()}};
    try
    {
        auto path = root_ / "sources.json";
        if (fs::exists(path))
        {
            auto data = Json::parse(read_file(path));
            if (data.contains("folders") && data["folders"].is_array())
                sources["folders"] = data["folders"];
        }
    }
    catch (const std::exception &)
    {
    }
    return sources;
}
void Library::save_sources(const Json &sources)
{
    write_atomic(root_ / "sources.json", sources.dump(2));
}
Json Library::status(const Json &meta)
{
    Json item = meta;
    item.erase("files");
    std::error_code ec;
    std::string state = "ready";
    const bool exists = fs::exists(path8(meta.value("path", "")), ec);
    // A removed dictionary has no index; only whether its file still exists matters.
    item["removed"] = meta.value("removed", false);
    if (item["removed"] == true)
    {
        item["fileMissing"] = !exists;
        item["status"] = "removed";
        return item;
    }
    if (!exists)
        state = "missing";
    else if (meta.value("indexVersion", 0) != index_version)
        state = "stale";
    else if (meta.contains("files"))
        for (auto &f : meta["files"])
        {
            auto p = path8(f.value("path", ""));
            auto size = fs::file_size(p, ec);
            if (ec || size != f.value("size", uint64_t(0)))
            {
                state = "stale";
                break;
            }
        }
    item["status"] = state;
    return item;
}
Json Library::list()
{
    std::lock_guard lock(mutex_);
    Json result = Json::array();
    for (auto &meta : load_entries())
        result.push_back(status(meta));
    return result;
}
Json Library::entry(const std::string &id)
{
    for (auto &meta : load_entries())
        if (meta.value("id", "") == id)
            return meta;
    throw std::runtime_error("找不到该词典");
}
std::shared_ptr<Dictionary> Library::open(const std::string &id)
{
    fs::path path;
    {
        std::lock_guard lock(mutex_);
        if (auto it = open_.find(id); it != open_.end())
            return it->second;
        path = path8(entry(id).value("path", ""));
    }
    // Reading a large dictionary's block tables takes a while; settings, lists and other
    // dictionaries stay available meanwhile. Two threads opening it at once keep the first.
    std::shared_ptr<Dictionary> dict = open_dictionary(path);
    std::lock_guard lock(mutex_);
    return open_.try_emplace(id, std::move(dict)).first->second;
}
int Library::number_for(sqlite3 *db, const std::string &id)
{
    {
        Statement find(db, "SELECT num FROM dicts WHERE id=?");
        find.bind(1, id);
        if (find.step())
            return static_cast<int>(find.integer(0));
    }
    Statement insert(db, "INSERT INTO dicts(id) VALUES(?)");
    insert.bind(1, id);
    insert.step();
    return static_cast<int>(sqlite3_last_insert_rowid(db));
}
std::vector<std::pair<int, std::string>> Library::enabled_numbers(const std::vector<std::string> &scope)
{
    std::vector<std::string> ids;
    {
        std::lock_guard lock(mutex_);
        for (auto &meta : load_entries())
        {
            auto id = meta.value("id", "");
            if (meta.value("enabled", true) && !meta.value("removed", false) &&
                (scope.empty() || std::find(scope.begin(), scope.end(), id) != scope.end()))
                ids.push_back(id);
        }
    }
    std::vector<std::pair<int, std::string>> result;
    std::lock_guard lock(db_mutex_);
    Statement find(db_, "SELECT num FROM dicts WHERE id=?");
    for (auto &id : ids)
    {
        find.reset();
        find.bind(1, id);
        if (find.step())
            result.emplace_back(static_cast<int>(find.integer(0)), id);
    }
    return result;
}

Json Library::build(const fs::path &path, const std::string &id, const Progress &progress)
{
    auto dict = open_dictionary(path);
    const auto name = dict->title();
    Database database(root_ / "index.db");
    auto *db = database.db;
    exec(db, "BEGIN IMMEDIATE");
    try
    {
        int num = number_for(db, id);
        {
            Statement clear_words(db, "DELETE FROM words WHERE dict=?");
            clear_words.bind(1, num).step();
            Statement clear_resources(db, "DELETE FROM resources WHERE dict=?");
            clear_resources.bind(1, num).step();
        }
        Statement word(db, "INSERT INTO words(dict, key, word, a, b) VALUES(?,?,?,?,?)");
        Statement resource(db, "INSERT OR IGNORE INTO resources(dict, key, volume, a, b) VALUES(?,?,?,?,?)");
        uint64_t words = 0, resources = 0;
        double last = -1;
        IndexSink sink;
        sink.word = [&](std::string_view w, uint64_t a, uint64_t b) {
            auto key = fold_key(w);
            if (key.empty())
                return;
            word.reset();
            word.bind(1, num).bind(2, key).bind(3, w).bind(4, static_cast<int64_t>(a)).bind(5, static_cast<int64_t>(b));
            word.step();
            ++words;
        };
        sink.resource = [&](std::string_view p, int volume, uint64_t a, uint64_t b) {
            resource.reset();
            resource.bind(1, num).bind(2, lower_text(p)).bind(3, volume).bind(4, static_cast<int64_t>(a))
                .bind(5, static_cast<int64_t>(b));
            resource.step();
            ++resources;
        };
        sink.progress = [&](double fraction) {
            if (progress && (fraction - last >= 0.01 || fraction >= 1.0))
            {
                last = fraction;
                progress({{"name", name}, {"fraction", fraction}});
            }
        };
        dict->index(sink);
        exec(db, "COMMIT");
        forget_cached(true);
        Json meta = {{"id", id},
                     {"path", utf8(path)},
                     {"format", dict->format()},
                     {"name", name},
                     {"enabled", true},
                     {"entries", words},
                     {"resources", resources},
                     {"hasIcon", dict->icon().has_value()},
                     {"indexVersion", index_version},
                     {"indexedAt", now_ms()},
                     {"files", file_stamps(dict->files())}};
        return meta;
    }
    catch (...)
    {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

namespace
{
fs::path full_path(const fs::path &path)
{
    std::error_code ec;
    auto result = fs::weakly_canonical(fs::absolute(path), ec);
    return ec ? fs::absolute(path) : result;
}
// Whether `child` is `parent` or lies inside it (Windows paths compare case-insensitively).
bool within(const fs::path &child, const fs::path &parent)
{
    auto c = lower_text(utf8(child.lexically_normal())), p = lower_text(utf8(parent.lexically_normal()));
    std::replace(c.begin(), c.end(), '\\', '/');
    std::replace(p.begin(), p.end(), '\\', '/');
    while (p.size() > 1 && p.back() == '/')
        p.pop_back();
    return c == p || (c.starts_with(p) && c[p.size()] == '/');
}
} // namespace

Json Library::add(const std::vector<fs::path> &paths, const Progress &progress)
{
    return add_paths(paths, progress, false);
}

Json Library::rescan(const Progress &progress)
{
    std::vector<fs::path> existing;
    {
        std::lock_guard lock(mutex_);
        // Keep the document alive: a range-for over load_sources()["folders"] would iterate a
        // member of a temporary that is already destroyed (C++20 range-for lifetime rules).
        const auto sources = load_sources();
        for (auto &folder : sources["folders"])
        {
            std::error_code ec;
            auto path = path8(folder.get<std::string>());
            if (fs::is_directory(path, ec))
                existing.push_back(path);
        }
    }
    auto result = existing.empty()
                      ? Json{{"dictionaries", list()}, {"added", 0}, {"skipped", 0}, {"errors", Json::array()}}
                      : add_paths(existing, progress, true);
    result["folders"] = existing.size();
    return result;
}

Json Library::folders()
{
    std::lock_guard lock(mutex_);
    Json result = Json::array();
    const auto sources = load_sources();
    for (auto &folder : sources["folders"])
    {
        std::error_code ec;
        result.push_back({{"path", folder}, {"exists", fs::is_directory(path8(folder.get<std::string>()), ec)}});
    }
    return result;
}

Json Library::remove_folder(const std::string &path)
{
    {
        std::lock_guard lock(mutex_);
        auto sources = load_sources();
        Json next = Json::array();
        for (auto &folder : sources["folders"])
            if (folder.get<std::string>() != path)
                next.push_back(folder);
        sources["folders"] = next;
        save_sources(sources);
    }
    return folders();
}

Json Library::add_paths(const std::vector<fs::path> &paths, const Progress &progress, bool rescan)
{
    // Each candidate remembers whether the user picked it directly or it was found in a folder.
    std::vector<std::pair<fs::path, bool>> candidates;
    Json errors = Json::array();
    std::vector<fs::path> picked_folders;
    for (auto &input : paths)
    {
        std::error_code ec;
        if (fs::is_directory(input, ec))
        {
            picked_folders.push_back(full_path(input));
            for (fs::recursive_directory_iterator it(input, fs::directory_options::skip_permission_denied, ec), end;
                 it != end; it.increment(ec))
            {
                if (ec)
                    break;
                if (it->is_regular_file(ec) && is_dictionary_file(it->path()))
                    candidates.emplace_back(it->path(), true);
            }
        }
        else if (is_dictionary_file(input))
            candidates.emplace_back(input, false);
        else
            errors.push_back(utf8(input.filename()) + ": 请选择 .mdx 或 .ifo 文件");
    }
    std::sort(candidates.begin(), candidates.end());
    if (!rescan)
    {
        std::lock_guard lock(mutex_);
        auto sources = load_sources();
        {
            // Remember new folders; one inside a remembered folder is already covered, and one
            // that contains remembered folders replaces them.
            for (auto &folder : picked_folders)
            {
                Json kept = Json::array();
                bool covered = false;
                for (auto &known : sources["folders"])
                {
                    auto known_path = path8(known.get<std::string>());
                    if (within(folder, known_path))
                        covered = true;
                    if (covered || !within(known_path, folder))
                        kept.push_back(known);
                }
                if (!covered)
                    kept.push_back(utf8(folder));
                sources["folders"] = kept;
            }
            save_sources(sources);
        }
    }
    int added = 0, skipped = 0;
    for (size_t i = 0; i < candidates.size(); ++i)
    {
        auto path = full_path(candidates[i].first);
        auto id = make_id(path);
        bool removed = false, known = false;
        {
            std::lock_guard lock(mutex_);
            for (auto &m : load_entries())
                if (m.value("id", "") == id)
                    known = true, removed = m.value("removed", false);
        }
        if (known)
        {
            // A removed dictionary stays in the "removed" group when its folder is scanned; picking
            // its file directly restores it.
            if (removed && !rescan && !candidates[i].second)
            {
                try
                {
                    restore(id, progress);
                    ++added;
                }
                catch (const std::exception &e)
                {
                    errors.push_back(utf8(path.filename()) + ": " + e.what());
                }
            }
            else
                ++skipped;
            continue;
        }
        try
        {
            auto meta = build(path, id, [&](const Json &p) {
                if (progress)
                {
                    auto event = p;
                    event["index"] = i;
                    event["count"] = candidates.size();
                    progress(event);
                }
            });
            std::lock_guard lock(mutex_);
            auto list = load_entries();
            list.push_back(meta);
            save_entries(list);
            ++added;
        }
        catch (const std::exception &e)
        {
            errors.push_back(utf8(path.filename()) + ": " + e.what());
        }
    }
    if (candidates.empty() && errors.empty() && !rescan)
        errors.push_back("所选位置没有找到 .mdx 或 .ifo 词典");
    return {{"dictionaries", list()}, {"added", added}, {"skipped", skipped}, {"errors", errors}};
}

void Library::remove(const std::string &id)
{
    {
        // The entry stays, marked removed, so the library can list it and folder scans skip it;
        // only its index is dropped.
        std::lock_guard lock(mutex_);
        auto list = load_entries();
        for (auto &m : list)
            if (m.value("id", "") == id)
            {
                m["removed"] = true;
                m["enabled"] = false;
            }
        save_entries(list);
        open_.erase(id);
    }
    drop_index(id);
}

Json Library::restore(const std::string &id, const Progress &progress)
{
    Json old;
    {
        std::lock_guard lock(mutex_);
        old = entry(id);
        open_.erase(id);
    }
    auto meta = build(path8(old.value("path", "")), id, progress);
    std::lock_guard lock(mutex_);
    auto list = load_entries();
    for (auto &m : list)
        if (m.value("id", "") == id)
            m = meta; // enabled, no longer removed
    save_entries(list);
    Json result = Json::array();
    for (auto &item : list)
        result.push_back(status(item));
    return result;
}

Json Library::forget(const std::string &id)
{
    std::lock_guard lock(mutex_);
    auto list = load_entries();
    Json next = Json::array();
    for (auto &m : list)
    {
        if (m.value("id", "") != id)
            next.push_back(m);
        // The removed entry is what keeps folder scans from adding the file again, so it may
        // only be forgotten once the file itself is gone.
        else
        {
            std::error_code ec;
            if (!m.value("removed", false) || fs::exists(path8(m.value("path", "")), ec))
                throw std::runtime_error("只能清除文件已不存在的已移除词典");
        }
    }
    save_entries(next);
    Json result = Json::array();
    for (auto &item : next)
        result.push_back(status(item));
    return result;
}

void Library::drop_index(const std::string &id)
{
    Database database(root_ / "index.db");
    exec(database.db, "BEGIN IMMEDIATE");
    {
        Statement find(database.db, "SELECT num FROM dicts WHERE id=?");
        find.bind(1, id);
        if (find.step())
        {
            auto num = find.integer(0);
            Statement w(database.db, "DELETE FROM words WHERE dict=?");
            w.bind(1, num).step();
            Statement r(database.db, "DELETE FROM resources WHERE dict=?");
            r.bind(1, num).step();
            Statement d(database.db, "DELETE FROM dicts WHERE num=?");
            d.bind(1, num).step();
        }
    }
    exec(database.db, "COMMIT");
    forget_cached(true);
}

Json Library::update(const std::string &id, const Json &patch)
{
    std::lock_guard lock(mutex_);
    auto list = load_entries();
    for (auto &m : list)
        if (m.value("id", "") == id)
        {
            if (patch.contains("enabled") && patch["enabled"].is_boolean())
            {
                if (m.value("removed", false) && patch["enabled"] == true)
                    throw std::runtime_error("该词典已移除，请先恢复");
                m["enabled"] = patch["enabled"];
            }
            if (patch.contains("name") && patch["name"].is_string())
            {
                auto name = trim(patch["name"].get<std::string>());
                if (!name.empty() && name.size() < 300)
                    m["name"] = name;
            }
        }
    save_entries(list);
    Json result = Json::array();
    for (auto &meta : list)
        result.push_back(status(meta));
    return result;
}

Json Library::reorder(const Json &ids)
{
    std::lock_guard lock(mutex_);
    auto list = load_entries();
    Json next = Json::array();
    std::set<std::string> placed;
    if (ids.is_array())
        for (auto &id : ids)
            for (auto &m : list)
                if (id.is_string() && m.value("id", "") == id.get<std::string>() && placed.insert(id).second)
                    next.push_back(m);
    for (auto &m : list)
        if (!placed.count(m.value("id", "")))
            next.push_back(m);
    save_entries(next);
    Json result = Json::array();
    for (auto &meta : next)
        result.push_back(status(meta));
    return result;
}

Json Library::reindex(const std::string &id, const Progress &progress)
{
    Json old;
    {
        std::lock_guard lock(mutex_);
        old = entry(id);
        if (old.value("removed", false))
            throw std::runtime_error("该词典已移除，请先恢复");
        open_.erase(id);
    }
    auto meta = build(path8(old.value("path", "")), id, progress);
    meta["enabled"] = old.value("enabled", true);
    if (old.contains("name"))
        meta["name"] = old["name"];
    std::lock_guard lock(mutex_);
    auto list = load_entries();
    for (auto &m : list)
        if (m.value("id", "") == id)
            m = meta;
    save_entries(list);
    Json result = Json::array();
    for (auto &item : list)
        result.push_back(status(item));
    return result;
}

Json Library::info(const std::string &id)
{
    Json meta;
    {
        std::lock_guard lock(mutex_);
        meta = entry(id);
    }
    auto result = status(meta);
    Json files = Json::array();
    if (meta.contains("files"))
        for (auto &f : meta["files"])
            files.push_back({{"path", f.value("path", "")}, {"size", f.value("size", uint64_t(0))}});
    result["files"] = files;
    return result;
}

Json Library::suggest(const std::string &query, size_t limit, const std::vector<std::string> &scope)
{
    Json result = Json::array();
    std::vector<std::string> keys;
    for (auto &w : [&] {
             std::vector<std::string> all = {query};
             for (auto &v : chinese_variants(query))
                 all.push_back(v);
             return all;
         }())
        if (auto key = fold_key(w); !key.empty() && std::find(keys.begin(), keys.end(), key) == keys.end())
            keys.push_back(key);
    if (keys.empty())
        return result;
    std::unordered_set<int> enabled;
    for (auto &[num, id] : enabled_numbers(scope))
        enabled.insert(num);
    if (enabled.empty())
        return result;
    // Restrict the range scan to the searched dictionaries, so a narrow scope still fills the
    // list (the numbers are integers from our own table, safe to inline).
    std::string in;
    for (int num : enabled)
        in += (in.empty() ? "" : ",") + std::to_string(num);
    const auto sql =
        "SELECT key, word, dict FROM words WHERE key >= ?1 AND key < ?2 AND dict IN (" + in + ") ORDER BY key LIMIT ?3";
    std::lock_guard lock(db_mutex_);
    // The typed writing comes first; its simplified/traditional variants fill the rest.
    std::unordered_set<std::string> seen;
    for (auto &key : keys)
    {
        Statement s(db_, sql.c_str());
        s.bind(1, key).bind(2, key + "\xf4\x8f\xbf\xbf").bind(3, static_cast<int64_t>(limit * 8));
        while (s.step() && result.size() < limit)
        {
            if (!enabled.count(static_cast<int>(s.integer(2))))
                continue;
            if (!seen.insert(s.text(0)).second)
                continue;
            result.push_back(s.text(1));
        }
        if (result.size() >= limit)
            break;
    }
    return result;
}

std::string Library::lookup_key(const Json &settings, const std::string &word, const std::vector<std::string> &scope)
{
    // Chinese variants widen a lookup; the scope narrows it.
    std::string key = settings.value("chineseConversion", false) ? "1" : "0";
    key += settings.value("chineseVariant", std::string()) + '\x1f';
    for (auto &id : scope)
        key += id + ',';
    return key + '\x1f' + word;
}
std::string Library::page_key(const Json &settings, const std::string &id, const std::string &word,
                              const std::string &theme, const std::string &script, const std::string &variant)
{
    // The traditional standard only matters when the page is shown in traditional characters.
    std::string standard;
    if (script == "t")
        standard = valid_chinese_variant(variant) && variant != "all"
                       ? variant
                       : settings.value("traditionalVariant", std::string("t"));
    return lookup_key(settings, word, {}) + '\x1f' + id + '\x1f' + theme + '\x1f' + script + '\x1f' + standard;
}
std::optional<Json> Library::cached_lookup(const std::string &word, const std::vector<std::string> &scope)
{
    std::string key;
    {
        // The settings as last read: no disk access on the caller's (UI) thread.
        std::lock_guard lock(mutex_);
        if (!settings_)
            return std::nullopt;
        key = lookup_key(*settings_, trim(word), scope);
    }
    return lookups_.get(key);
}
std::optional<std::string> Library::cached_article_page(const std::string &id, const std::string &word,
                                                        const std::string &theme, const std::string &script,
                                                        const std::string &variant)
{
    std::string key;
    {
        std::lock_guard lock(mutex_);
        if (!settings_)
            return std::nullopt;
        key = page_key(*settings_, id, word, theme, script, variant);
    }
    return pages_.get(key);
}
void Library::warm_up()
{
    // Loads the OpenCC converters a Chinese lookup needs, if variant lookup is on.
    chinese_variants("中文");
    for (auto &[num, id] : enabled_numbers())
        try
        {
            open(id);
        }
        catch (const std::exception &)
        {
        }
}

Json Library::lookup(const std::string &input, const std::vector<std::string> &scope)
{
    auto word = trim(input);
    // Read before anything the result depends on: a change meanwhile keeps it out of the cache.
    const auto generation = lookups_.generation();
    const auto key = lookup_key(settings(), word, scope);
    if (auto hit = lookups_.get(key))
        return *hit;
    auto order = enabled_numbers(scope);
    std::map<std::string, std::string> names;
    {
        std::lock_guard lock(mutex_);
        for (auto &m : load_entries())
            names[m.value("id", "")] = m.value("name", "");
    }
    // Counts entries per dictionary over several writings of the word; `matched` collects the
    // writings that were found at all.
    auto find = [&](const std::vector<std::string> &writings, std::vector<std::string> *matched) {
        Json hits = Json::array();
        std::map<int, int64_t> counts;
        std::vector<std::string> keys;
        {
            std::lock_guard lock(db_mutex_);
            for (auto &w : writings)
            {
                auto key = fold_key(w);
                if (key.empty() || std::find(keys.begin(), keys.end(), key) != keys.end())
                    continue;
                keys.push_back(key);
                Statement s(db_, "SELECT dict, COUNT(*) FROM words WHERE key=? GROUP BY dict");
                s.bind(1, key);
                bool any = false;
                while (s.step())
                {
                    counts[static_cast<int>(s.integer(0))] += s.integer(1);
                    any = true;
                }
                if (any && matched)
                    matched->push_back(w);
            }
        }
        for (auto &[num, id] : order)
            if (auto it = counts.find(num); it != counts.end())
                hits.push_back({{"id", id}, {"name", names[id]}, {"count", it->second}});
        return hits;
    };
    auto variants = chinese_variants(word);
    std::vector<std::string> writings = {word}, matched;
    writings.insert(writings.end(), variants.begin(), variants.end());
    Json result = {{"word", word}, {"query", word}, {"results", find(writings, &matched)}};
    // Simplified/traditional writings that also matched, for the result header.
    Json also = Json::array();
    for (auto &m : matched)
        if (m != word)
            also.push_back(m);
    if (!also.empty())
        result["variants"] = also;
    if (result["results"].empty())
        for (auto &base : english_base_forms(word))
        {
            auto hits = find({base}, nullptr);
            if (!hits.empty())
            {
                result["word"] = base;
                result["results"] = hits;
                break;
            }
        }
    if (result["results"].empty())
        result["suggestions"] =
            suggest(word.substr(0, std::max<size_t>(1, word.size() > 3 ? word.size() - 1 : word.size())), 12, scope);
    lookups_.put(key, result, generation);
    return result;
}

std::string Library::page(const std::string &theme, const std::string &body)
{
    return "<!DOCTYPE html><html data-dr-theme=\"" + html_escape(theme) +
           "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<link rel=\"stylesheet\" href=\"https://app.dr-dict.local/frame.css\">"
           "<script src=\"https://app.dr-dict.local/frame.js\"></script></head><body>" +
           body + "</body></html>";
}

std::vector<std::string> Library::articles(const std::string &id, const std::string &word, size_t limit)
{
    auto dict = open(id);
    int num = 0;
    std::vector<std::pair<uint64_t, uint64_t>> queue;
    auto collect = [&](const std::string &w) {
        std::lock_guard lock(db_mutex_);
        if (!num)
        {
            Statement n(db_, "SELECT num FROM dicts WHERE id=?");
            n.bind(1, id);
            if (!n.step())
                return;
            num = static_cast<int>(n.integer(0));
        }
        Statement s(db_, "SELECT a, b FROM words WHERE key=? AND dict=? ORDER BY rowid");
        s.bind(1, fold_key(w)).bind(2, num);
        while (s.step())
            queue.emplace_back(static_cast<uint64_t>(s.integer(0)), static_cast<uint64_t>(s.integer(1)));
    };
    collect(word);
    // The typed writing's articles come first, then those found under its other writings.
    for (auto &writing : chinese_variants(word))
        if (fold_key(writing) != fold_key(word))
            collect(writing);
    std::set<uint64_t> seen;
    std::vector<std::string> result;
    // Reference: GoldenDict-ng mdx.cc MdxArticleRequest::run follows "@@@LINK=" by queueing the
    // target's articles; here the hop count is bounded so redirect cycles terminate.
    for (size_t i = 0; i < queue.size() && i < 64 && result.size() < limit; ++i)
    {
        auto [a, b] = queue[i];
        if (!seen.insert(a).second)
            continue;
        auto text = dict->article(a, b);
        if (text.starts_with("@@@LINK="))
        {
            auto target = trim(text.substr(8));
            auto newline = target.find_first_of("\r\n");
            if (newline != std::string::npos)
                target = trim(target.substr(0, newline));
            collect(target);
            continue;
        }
        result.push_back(std::move(text));
    }
    return result;
}

std::string Library::article_page(const std::string &id, const std::string &word, const std::string &theme,
                                  const std::string &script, const std::string &variant)
{
    const auto generation = pages_.generation();
    const auto current = settings();
    const auto key = page_key(current, id, word, theme, script, variant);
    if (auto hit = pages_.get(key))
        return *hit;
    std::string body;
    int articles = 0;
    for (auto &text : this->articles(id, word))
    {
        if (articles++)
            body += "<hr class=\"dr-separator\">";
        body += "<div class=\"dr-entry\">" + text + "</div>";
    }
    if (!articles)
        body = "<p class=\"dr-empty\">该词典中没有这个词条的正文。</p>";
    else if (script == "s" || script == "t")
    {
        // Shown in simplified or traditional characters on request (the switch in the article header).
        std::shared_ptr<ChineseVariants> chinese;
        {
            std::lock_guard lock(mutex_);
            chinese = chinese_;
        }
        // Traditional: the standard picked in the header, else the default from the settings.
        auto standard = variant;
        if (!valid_chinese_variant(standard) || standard == "all")
            standard = current.value("traditionalVariant", std::string("t"));
        if (chinese && chinese->available())
            body = chinese->convert_html(body, script, standard);
    }
    auto result = page(theme, body);
    pages_.put(key, result, generation);
    return result;
}

Json Library::brief(const std::string &input, size_t max_chars)
{
    const auto word = trim(input);
    Json result = {{"word", word}, {"found", false}};
    if (word.empty())
        return result;
    // Same search as the popup (variants, English base forms), then the first enabled dictionary
    // whose article has any text: dictionaries are tried in the user's order.
    auto found = lookup(word);
    const auto headword = found.value("word", word);
    if (!found.contains("results") || !found["results"].is_array())
        return result;
    for (const auto &hit : found["results"])
    {
        const auto id = hit.value("id", std::string());
        if (id.empty())
            continue;
        for (auto &html : articles(id, headword, 4))
        {
            auto text = article_text(html);
            // Most articles open with their headword; the caller already shows the word. Compared
            // byte for byte apart from ASCII case, and only when a word boundary follows it.
            const size_t n = headword.size();
            if (n < text.size() && lower_ascii(text.substr(0, n)) == lower_ascii(headword) &&
                !std::isalnum(static_cast<unsigned char>(text[n])) && static_cast<unsigned char>(text[n]) < 0x80)
                text = trim(text.substr(n));
            else if (n == text.size() && lower_ascii(text) == lower_ascii(headword))
                text.clear();
            if (text.empty())
                continue;
            result["found"] = true;
            result["headword"] = headword;
            result["dictionary"] = hit.value("name", std::string());
            result["text"] = truncate_text(text, max_chars);
            return result;
        }
    }
    return result;
}

std::string Library::about_page(const std::string &id, const std::string &theme)
{
    auto dict = open(id);
    auto description = dict->description();
    if (trim(description).empty())
        description = "<p class=\"dr-empty\">该词典没有提供简介。</p>";
    return page(theme, "<div class=\"dr-about\">" + description + "</div>");
}

std::optional<Resource> Library::resource(const std::string &id, const std::string &raw_path)
{
    auto path = clean_resource_path(raw_path);
    if (path.empty())
        return std::nullopt;
    auto dict = open(id);
    // Reference: GoldenDict-ng MdxDictionary::loadResourceFile lets a file beside the dictionary
    // override the same name inside the .mdd volumes.
    std::error_code ec;
    auto folder = dict->resource_folder();
    auto local = folder / path8(path);
    // Resources repeat across articles (style sheets, scripts, fonts, icons); keep the recent ones.
    // A file's entry is named by its size and time, so editing it takes effect at once.
    const auto generation = resources_.generation();
    if (auto file = stamp(local); file && fs::is_regular_file(local, ec))
    {
        const auto key = "file\x1f" + utf8(local) + '\x1f' + std::to_string(file->time) + '\x1f' +
                         std::to_string(file->size);
        if (auto hit = resources_.get(key))
            return hit;
        Resource found{mime_type(local), read_file(local)};
        resources_.put(key, found, generation);
        return found;
    }
    const auto key = id + '\x1f' + lower_text(path);
    if (auto hit = resources_.get(key))
        return hit;
    int num = 0;
    for (int hop = 0; hop < 4; ++hop)
    {
        int volume = 0;
        uint64_t a = 0, b = 0;
        {
            std::lock_guard lock(db_mutex_);
            if (!num)
            {
                Statement n(db_, "SELECT num FROM dicts WHERE id=?");
                n.bind(1, id);
                if (!n.step())
                    return std::nullopt;
                num = static_cast<int>(n.integer(0));
            }
            Statement s(db_, "SELECT volume, a, b FROM resources WHERE dict=? AND key=?");
            s.bind(1, num).bind(2, lower_text(path));
            if (!s.step())
                return std::nullopt;
            volume = static_cast<int>(s.integer(0));
            a = static_cast<uint64_t>(s.integer(1));
            b = static_cast<uint64_t>(s.integer(2));
        }
        auto data = dict->resource(volume, a, b);
        // Resource redirects are stored as UTF-16LE "@@@LINK=target".
        static const std::string link("@\0@\0@\0L\0I\0N\0K\0=\0", 16);
        if (data.size() > link.size() && data.compare(0, link.size(), link) == 0)
        {
            path = clean_resource_path(trim(to_utf8(data.substr(link.size()), "UTF-16LE")));
            continue;
        }
        Resource found{mime_type(path8(path)), std::move(data), true};
        resources_.put(key, found, generation);
        return found;
    }
    return std::nullopt;
}

std::optional<Resource> Library::icon(const std::string &id)
{
    auto dict = open(id);
    auto path = dict->icon();
    if (!path)
        return std::nullopt;
    return Resource{mime_type(*path), read_file(*path)};
}
} // namespace dr
