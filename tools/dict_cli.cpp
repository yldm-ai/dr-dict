// Command-line access to the engine for validating real dictionaries outside the GUI.
//   dr-dict-cli <data-dir> add <file-or-folder>...
//   dr-dict-cli <data-dir> list | folders | rescan | remove <dict-id> | suggest <prefix> | lookup <word>
//   dr-dict-cli <data-dir> bench <rounds> <word>...   (lookup, article pages and their resources, timed)
//   dr-dict-cli <data-dir> variants <chinese-word> [t|tw|twp|hk|all]
//   dr-dict-cli <data-dir> article <dict-id> <word> | resource <dict-id> <path> [save-as]
//   dr-dict-cli <data-dir> wiki <en|zh> <saved-parse-reply.json> [save-as.html]
#include "dr/library.h"
#include "dr/online.h"
#include "dr/text.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <set>
#include <windows.h>
using namespace dr;
int wmain(int argc, wchar_t **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 3)
    {
        std::cerr << "usage: dr-dict-cli <data-dir> <command> [args]\n";
        return 2;
    }
    try
    {
        Library library(argv[1]);
        wchar_t executable[MAX_PATH]{};
        GetModuleFileNameW(nullptr, executable, MAX_PATH);
        const auto opencc = fs::path(executable).parent_path() / "opencc";
        library.set_opencc_dir(opencc);
        auto command = narrow(argv[2]);
        auto arg = [&](int i) { return i < argc ? narrow(argv[i]) : std::string(); };
        auto started = std::chrono::steady_clock::now();
        if (command == "add")
        {
            std::vector<fs::path> paths;
            for (int i = 3; i < argc; ++i)
                paths.emplace_back(argv[i]);
            auto result = library.add(paths, [](const Json &p) {
                std::cerr << "\r" << p.value("name", "") << " " << int(p.value("fraction", 0.0) * 100) << "%   ";
            });
            std::cerr << "\n";
            result.erase("dictionaries");
            std::cout << result.dump(2) << "\n";
        }
        else if (command == "list")
            std::cout << library.list().dump(2) << "\n";
        else if (command == "remove")
            library.remove(arg(3));
        else if (command == "folders")
            std::cout << library.folders().dump(2) << "\n";
        else if (command == "rescan")
        {
            auto result = library.rescan({});
            result.erase("dictionaries");
            std::cout << result.dump(2) << "\n";
        }
        else if (command == "suggest")
            std::cout << library.suggest(arg(3), 20).dump(2) << "\n";
        else if (command == "lookup")
            std::cout << library.lookup(arg(3)).dump(2) << "\n";
        else if (command == "bench")
        {
            // What a lookup in the window costs once the process is warm: the lookup itself, then
            // every hit's article frame, repeated over several rounds. bench <rounds> <word>...
            const int rounds = std::max(1, std::stoi(arg(3)));
            using clock = std::chrono::steady_clock;
            auto ms = [](clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
            for (int round = 1; round <= rounds; ++round)
                for (int i = 4; i < argc; ++i)
                {
                    const auto word = arg(i);
                    auto t0 = clock::now();
                    auto found = library.lookup(word);
                    auto t1 = clock::now();
                    size_t bytes = 0;
                    std::vector<std::pair<std::string, std::string>> pages;
                    for (auto &hit : found["results"])
                    {
                        pages.emplace_back(hit["id"], library.article_page(hit["id"], found.value("word", word), "light"));
                        bytes += pages.back().second.size();
                    }
                    auto t2 = clock::now();
                    // Relative src/href values: what the frame then asks the resource handler for.
                    size_t resources = 0, resource_bytes = 0;
                    for (auto &[id, page] : pages)
                    {
                        std::set<std::string> seen;
                        for (const char *attribute : {"src=\"", "href=\""})
                            for (size_t at = page.find(attribute); at != std::string::npos; at = page.find(attribute, at + 1))
                            {
                                auto start = at + std::strlen(attribute);
                                auto value = page.substr(start, page.find('"', start) - start);
                                if (value.empty() || value.find(':') != std::string::npos || value[0] == '#' ||
                                    !seen.insert(value).second)
                                    continue;
                                if (auto r = library.resource(id, value))
                                    ++resources, resource_bytes += r->data.size();
                            }
                    }
                    auto t3 = clock::now();
                    std::printf("round %d %-8s lookup %6.2f ms  articles(%zu) %7.2f ms %8zu B  resources(%zu) %8.2f ms %9zu B\n",
                                round, word.c_str(), ms(t1 - t0), found["results"].size(), ms(t2 - t1), bytes,
                                resources, ms(t3 - t2), resource_bytes);
                }
        }
        else if (command == "variants")
        {
            // Other writings of a Chinese word, independent of the saved settings.
            ChineseVariants variants(opencc);
            std::cout << Json(variants.expand(arg(3), argc > 4 ? arg(4) : "all")).dump(2) << "\n";
        }
        else if (command == "article")
            std::cout << library.article_page(arg(3), arg(4), "light") << "\n";
        else if (command == "wiki")
        {
            // A saved action=parse reply rendered as its article frame, to check the rewriting
            // against real pages: wiki <en|zh> <reply.json> [save-as.html]
            const auto *site = find_wiki_site(arg(3));
            if (!site)
                throw std::runtime_error("unknown wiki site");
            auto article = parse_wiki_reply(*site, read_file(argv[4]));
            if (!article)
            {
                std::cerr << "no page\n";
                return 1;
            }
            auto page = wiki_page(*site, *article, "light");
            std::cout << article->title << ": " << page.size() << " bytes\n";
            if (argc > 5)
                write_file(argv[5], page);
        }
        else if (command == "resource")
        {
            auto r = library.resource(arg(3), arg(4));
            if (!r)
            {
                std::cerr << "not found\n";
                return 1;
            }
            std::cout << r->mime << " " << r->data.size() << " bytes\n";
            if (argc > 5)
                write_file(argv[5], r->data);
        }
        else
        {
            std::cerr << "unknown command\n";
            return 2;
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        std::cerr << "(" << ms.count() << " ms)\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
