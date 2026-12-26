// The asset browser's data (docs/editor.md): roots, each a folder tree and the assets in it. A
// root is a BrowserSource: today the asset directory (AssetDirSource); later a read-only "Stock"
// root (the game's own models and templates, OPEN) is a second source added next to it. GTK-free;
// the Mc2vrAssetBrowser widget shows it.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace mc2vr::editor {

class Project;

// One asset of a root.
struct BrowserEntry {
    std::string id;       // what opens it: for the asset dir its file ("rigs/player_gear.toml")
    std::string name;     // shown: the file's stem ("player_gear")
    std::string kind;     // "model", "model_fragment", "template", ...
    std::string folder;   // '/'-separated folder path within the root ("rigs"; "" = the root)
    bool fragment = false;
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

private:
    const Project *project_;
};

class Browser {
public:
    // Root indices are stable (in the order added).
    std::size_t add_root(std::unique_ptr<BrowserSource> source);
    std::size_t root_count() const { return roots_.size(); }
    const BrowserSource &source(std::size_t root) const { return *roots_.at(root).source; }
    const FolderNode &tree(std::size_t root) const { return roots_.at(root).tree; }
    // The folder node at `path` of a root, or null.
    const FolderNode *folder(std::size_t root, const std::string &path) const;
    // Rescans every root (files added / removed on disk).
    void refresh();

    // The entries directly in a folder ("" = the root's own) matching `filter`, by name: a file
    // browser's listing (subfolders are the folder node's children).
    std::vector<BrowserEntry> list(std::size_t root, const std::string &folder, const std::string &filter = {}) const;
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
    std::vector<Root> roots_;
};

}  // namespace mc2vr::editor
