// The asset browser's data (docs/editor.md): roots, each a folder tree and the assets in it. A
// root is a BrowserSource: the asset directory (AssetDirSource) and, with game data, the read-only
// "stock" root (StockSource: the game's own models and templates). GTK-free; the
// Mc2vrAssetBrowser widget shows it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mc2vr::assets {
class World;
}

namespace mc2vr::editor {

class Project;

// A stock template's category by the components it has (the first rule that matches: characters,
// vehicles, weapons, turrets, seats, pickups, buildings, effects, ai, props; else other): the stock
// root's folder (templates/<category>) and the asset picker's category filter.
std::string template_category(const assets::World &world, std::uint32_t id);

// One asset of a root.
struct BrowserEntry {
    std::string id;       // what opens it: for the asset dir its file ("rigs/player_gear.toml")
    std::string name;     // shown: the file's stem ("player_gear")
    std::string kind;     // "model", "model_fragment", "template", ...
    std::string folder;   // '/'-separated folder path within the root ("rigs"; "" = the root)
    std::string category; // a template: its category (template_category; ours: the stock template it
                          // overrides or derives from); "" = none
    bool fragment = false;
    std::string override_file;   // a stock entry: our asset file overriding it ("" = none)
};

// A folder of a root's tree. The root node has path "" and the source's label as name.
struct FolderNode {
    std::string name;
    std::string path;
    std::vector<FolderNode> children;   // by name
    std::size_t assets = 0;             // entries directly in this folder
    std::size_t total = 0;              // entries in this folder and below
};

class BrowserSource {
public:
    virtual ~BrowserSource() = default;
    virtual std::string label() const = 0;         // the root's name in the tree ("assets")
    virtual bool read_only() const = 0;            // entries open read-only (a stock root)
    virtual std::vector<std::string> folders() const = 0;   // every folder path below the root
    virtual std::vector<BrowserEntry> entries() const = 0;
    // Where an entry id or a folder path of the root is on disk (empty: nowhere, e.g. inside a wad).
    virtual std::filesystem::path disk_path(const std::string &) const { return {}; }
};

// The project's asset directory: its directories (hidden ones skipped) and its asset files
// (assets and fragments; package.toml and sources aren't assets).
class AssetDirSource : public BrowserSource {
public:
    explicit AssetDirSource(const Project &project) : project_(&project) {}
    std::string label() const override;
    bool read_only() const override { return false; }
    std::vector<std::string> folders() const override;
    std::vector<BrowserEntry> entries() const override;
    std::filesystem::path disk_path(const std::string &relative) const override;

private:
    const Project *project_;
};

// The game's own assets (Project::open opens their ids, StockRef::id, read-only): vz.wad's
// Models in models/<prefix>[/<type>] by name (`caracas_bld_x` -> models/caracas/bld), the unnamed
// ones (8 hex digits) in models/unnamed; the `world` templates by Name in templates/<category>,
// the category from the template's components; vz.wad's Animations in animations/<group> by the
// block holding each (docs/editor.md "Stock root"). The listing is the Project's (read once,
// Project::stock_entries); the overrides are looked up on each scan.
class StockSource : public BrowserSource {
public:
    explicit StockSource(const Project &project) : project_(&project) {}
    std::string label() const override { return "stock"; }
    bool read_only() const override { return true; }
    std::vector<std::string> folders() const override { return {}; }
    std::vector<BrowserEntry> entries() const override;

private:
    const Project *project_;
};

// What a browser lists: only entries of these kinds (empty: any) and, if set, of that template
// category. A filtered browser's folders are those holding a matching entry (an asset picker's).
struct BrowserFilter {
    std::vector<std::string> kinds;
    std::string category;
    bool empty() const { return kinds.empty() && category.empty(); }
    bool matches(const BrowserEntry &e) const;
};

class Browser {
public:
    Browser() = default;
    explicit Browser(BrowserFilter filter) : filter_(std::move(filter)) {}
    const BrowserFilter &filter() const { return filter_; }
    // Root indices are stable (in the order added).
    std::size_t add_root(std::unique_ptr<BrowserSource> source);
    std::size_t root_count() const { return roots_.size(); }
    const BrowserSource &source(std::size_t root) const { return *roots_.at(root).source; }
    const FolderNode &tree(std::size_t root) const { return roots_.at(root).tree; }
    // The folder node at `path` of a root, or null.
    const FolderNode *folder(std::size_t root, const std::string &path) const;
    // Rescans every root (files added / removed on disk, a new asset); false if no listing changed.
    bool refresh();

    // Where a listing looks: the folder's own entries (a file browser's listing; subfolders are
    // the folder node's children), or every entry of the root (a global search).
    enum class Scope { Folder, Root };
    // The entries of `folder` ("" = the root's own; ignored for Scope::Root) of a root whose name
    // matches `filter` (the browser's BrowserFilter applied at every scan: the tree and the counts
    // too).
    std::vector<BrowserEntry> list(std::size_t root, const std::string &folder, const std::string &filter = {},
                                   Scope scope = Scope::Folder) const;
    // The folders of `folder` (its subfolders; Scope::Root: every folder below the root) whose
    // name matches `filter`, depth-first in name order.
    std::vector<const FolderNode *> folders(std::size_t root, const std::string &folder, const std::string &filter = {},
                                            Scope scope = Scope::Folder) const;
    // The entry `id` of a root, or null.
    const BrowserEntry *find(std::size_t root, const std::string &id) const;
    // The listing's filter: `filter` is a case-insensitive substring of `name` ("" matches all).
    static bool matches(const std::string &name, const std::string &filter);

private:
    struct Root {
        std::unique_ptr<BrowserSource> source;
        FolderNode tree;
        std::vector<BrowserEntry> entries;
    };
    void scan(Root &r);
    BrowserFilter filter_;
    std::vector<Root> roots_;
};

}  // namespace mc2vr::editor
