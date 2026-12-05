#pragma once
#include "dr/chinese.h"
#include "dr/dictionary.h"
#include "dr/recent_cache.h"
#include <map>
#include <mutex>
#include <optional>
struct sqlite3;
namespace dr
{
struct Resource
{
    std::string mime;
    std::string data;
    // From the dictionary's own archive (.mdd), which only changes when it is indexed again; a
    // file beside the dictionary may be edited at any time.
    bool archived = false;
};

// Owns the user's dictionary list, settings, history and the shared headword index.
// Dictionary files stay where the user keeps them; only the index lives in the data folder.
class Library
{
  public:
    using Progress = std::function<void(const Json &)>;
    explicit Library(fs::path root);
    ~Library();
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    const fs::path &root() const { return root_; }
    /** Folder with OpenCC's configs and dictionaries; without it Chinese variant lookup is off. */
    void set_opencc_dir(const fs::path &dir);
    /** Whether OpenCC data was found, so the variant settings can work. */
    bool chinese_available();
    /** Other writings of `word` that lookups also search, per the current settings. */
    std::vector<std::string> chinese_variants(const std::string &word);

    Json list();
    Json settings();
    Json save_settings(const Json &patch);
    static Json default_settings();
    // The interface background image: copied into <data>/backgrounds (the previous copy is
    // deleted) and named in the "backgroundImage" setting. Both return the settings.
    Json set_background_image(const fs::path &source);
    Json clear_background_image();
    /** The current background image when `name` is its stored name, for the resource handler. */
    std::optional<Resource> background_image(const std::string &name);
    Json history();
    Json remember(const std::string &word);
    Json clear_history();
    Json forget_word(const std::string &word);
    // Starred words, newest first ([{word, at}]); toggling a starred word removes it.
    Json favorites();
    Json toggle_favorite(const std::string &word);

    // Files (.mdx/.ifo) or folders scanned recursively. Folders are remembered for rescan().
    Json add(const std::vector<fs::path> &paths, const Progress &progress);
    // Scans the remembered folders again and adds dictionaries that appeared in them. Removed
    // dictionaries stay removed; picking one's file again restores it.
    Json rescan(const Progress &progress);
    // Remembered folders: [{path, exists}]. Forgetting one keeps the dictionaries found in it.
    Json folders();
    Json remove_folder(const std::string &path);
    // Moves a dictionary to the "removed" group: listed with status "removed", disabled, its
    // index dropped. restore() indexes it again; forget() drops the entry once its file is gone.
    void remove(const std::string &id);
    Json restore(const std::string &id, const Progress &progress);
    Json forget(const std::string &id);
    Json update(const std::string &id, const Json &patch);
    Json reorder(const Json &ids);
    Json reindex(const std::string &id, const Progress &progress);
    Json info(const std::string &id);

    // `scope` limits a search to these dictionary ids (still only enabled ones); empty means all.
    Json suggest(const std::string &query, size_t limit, const std::vector<std::string> &scope = {});
    // The last `recent_lookups` lookups (and the article pages shown for them) are kept in memory,
    // shared by every window; changing the dictionaries, their index or the Chinese variant
    // settings forgets them.
    Json lookup(const std::string &word, const std::vector<std::string> &scope = {});
    /**
     * A lookup or article page already in memory, without touching the disk, so the UI thread can
     * answer it at once. nullopt means it has to be computed (lookup / article_page).
     */
    std::optional<Json> cached_lookup(const std::string &word, const std::vector<std::string> &scope = {});
    std::optional<std::string> cached_article_page(const std::string &id, const std::string &word,
                                                   const std::string &theme, const std::string &script = "",
                                                   const std::string &variant = "");
    /** Loads what the first lookup would otherwise wait for: OpenCC and the enabled dictionaries. */
    void warm_up();
    static constexpr size_t recent_lookups = 100;
    // Complete HTML documents rendered inside the per-dictionary article frames.
    /**
     * `script`: "" as written, "s" simplified or "t" traditional (OpenCC, text only). `variant` is
     * the traditional standard (t, tw, twp, hk); empty or invalid uses the "traditionalVariant" setting.
     */
    std::string article_page(const std::string &id, const std::string &word, const std::string &theme,
                             const std::string &script = "", const std::string &variant = "");
    /**
     * A plain-text summary of `word` for other programs (an input method's candidate window):
     * {word, found, headword, dictionary, text}. `text` is the first enabled dictionary's article
     * with markup removed, its leading headword dropped and cut to `max_chars` characters.
     */
    Json brief(const std::string &word, size_t max_chars);
    std::string about_page(const std::string &id, const std::string &theme);
    std::optional<Resource> resource(const std::string &id, const std::string &path);
    std::optional<Resource> icon(const std::string &id);

    static constexpr int index_version = 1;

  private:
    struct Entry
    {
        Json meta;
        int number = 0;
    };
    Json load_entries();
    void save_entries(const Json &list);
    // sources.json: {"folders": [utf-8 paths]}
    void drop_index(const std::string &id);
    Json load_sources();
    void save_sources(const Json &sources);
    Json add_paths(const std::vector<fs::path> &paths, const Progress &progress, bool rescan);
    std::shared_ptr<Dictionary> open(const std::string &id);
    Json entry(const std::string &id);
    int number_for(sqlite3 *db, const std::string &id);
    Json build(const fs::path &path, const std::string &id, const Progress &progress);
    std::vector<std::pair<int, std::string>> enabled_numbers(const std::vector<std::string> &scope = {});
    Json status(const Json &meta);
    std::string page(const std::string &theme, const std::string &body);
    // Article HTML for `word` in one dictionary, redirects followed, at most `limit` articles.
    std::vector<std::string> articles(const std::string &id, const std::string &word,
                                      size_t limit = static_cast<size_t>(-1));

    // Cache keys: everything a lookup / an article page depends on besides the index itself.
    std::string lookup_key(const Json &settings, const std::string &word, const std::vector<std::string> &scope);
    std::string page_key(const Json &settings, const std::string &id, const std::string &word,
                         const std::string &theme, const std::string &script, const std::string &variant);
    // Forgets cached lookups and pages (and resources with `resources`) after the data changed.
    void forget_cached(bool resources);
    void store_settings(const Json &settings); // writes settings.json; mutex_ held

    // A JSON file read once and kept while its size and modification time stay the same, so
    // repeated reads cost a stat, and a change made by another process is still picked up.
    struct FileStamp
    {
        int64_t time = 0;
        uintmax_t size = 0;
        bool operator==(const FileStamp &) const = default;
    };
    static std::optional<FileStamp> stamp(const fs::path &file);

    fs::path root_;
    std::mutex mutex_;    // dictionaries.json, settings, history and the open cache
    std::mutex db_mutex_; // the shared read connection
    sqlite3 *db_ = nullptr;
    std::map<std::string, std::shared_ptr<Dictionary>> open_;
    std::shared_ptr<ChineseVariants> chinese_;
    // Under mutex_: the parsed settings.json (normalised) and dictionaries.json, with their stamps.
    std::optional<Json> settings_;
    std::optional<FileStamp> settings_stamp_;
    std::optional<Json> entries_;
    std::optional<FileStamp> entries_stamp_;
    RecentCache<Json> lookups_{recent_lookups};
    // Pages for those lookups (a word has a page per dictionary), bounded by size: some are large.
    RecentCache<std::string> pages_{recent_lookups * 8, 96u << 20,
                                    [](const std::string &page) { return page.size(); }};
    // Style sheets, scripts, fonts and images from .mdd archives, shared by the articles.
    RecentCache<Resource> resources_{2048, 64u << 20,
                                     [](const Resource &r) { return r.data.size() + r.mime.size(); }};
};

std::string mime_type(const fs::path &path);
// Colour schemes ("theme"): system, light, dark, and the built-in paper, green, gray (light) and
// night, mocha (dark).
bool valid_theme(const std::string &theme);
/** "system", "light" or "dark": the window mode a colour scheme uses. */
std::string theme_mode(const std::string &theme);
// Possible base forms for inflected English words ("studies" → "study"), tried after a miss.
std::vector<std::string> english_base_forms(const std::string &word);
} // namespace dr
