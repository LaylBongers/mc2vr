#include "assets/bootstrap.hpp"

#include "assets/layer.hpp"
#include "assets/toml_writer.hpp"

namespace mc2vr::assets::bootstrap {

namespace {

struct Changes {
    std::vector<std::string> added, forced;
};

std::string join(const std::vector<std::string> &v)
{
    std::string out;
    for (const std::string &s : v)
        out += (out.empty() ? "" : ", ") + s;
    return out;
}

// `want` into `have` (both tables): an absent key added, a table both hold merged key by key, any
// other value held left (force: replaced where it differs).
void merge(Value &have, const Value &want, bool force, const std::string &path, Changes &c)
{
    for (const auto &[k, w] : want.table) {
        const std::string at = path.empty() ? k : path + "." + k;
        Value *h = have.get(k);
        if (!h) {
            have.set(k, w);
            c.added.push_back(at);
        } else if (h->is_table() && w.is_table()) {
            merge(*h, w, force, at, c);
        } else if (force && !identical(*h, w)) {
            *h = w;
            c.forced.push_back(at);
        }
    }
}

void merge_row(Value &have, const Edit &e, bool force, Changes &c)
{
    Value *rows = have.get(e.rows);
    if (!rows || !rows->is_array()) {
        std::vector<Value> all = e.base;
        all.push_back(e.row);
        have.set(e.rows, Value::array(std::move(all)));
        c.added.push_back(e.rows);
        return;
    }
    const Value *key = e.row.get(e.match);
    const std::string at = e.rows + "[" + e.match + " = " + (key ? value_text(*key) : "?") + "]";
    for (Value &r : rows->arr) {
        const Value *k = r.is_table() ? r.get(e.match) : nullptr;
        if (k && key && *k == *key) {
            if (force && !identical(sorted(r), sorted(e.row))) {
                r = e.row;
                c.forced.push_back(at);
            }
            return;
        }
    }
    rows->arr.push_back(e.row);
    c.added.push_back(at);
}

}  // namespace

std::string Tally::summary(bool write) const
{
    return std::string(write ? "" : "would have: ") + "created " + std::to_string(created) + ", added to " +
           std::to_string(added) + ", forced " + std::to_string(forced) + ", left " + std::to_string(left) + " files" +
           (write ? "" : " (--write)");
}

std::string file_for(const Assets &assets, const std::string &name, const std::string &kind, const std::string &dir)
{
    if (const Asset *a = assets.find(name, kind))
        return a->file;
    return dir + "/" + file_stem_of(name) + ".toml";
}

Tally apply(const fs::path &assets_dir, const std::vector<Edit> &edits, bool force, bool write)
{
    Tally t;
    for (const Edit &e : edits) {
        const fs::path f = assets_dir / e.file;
        std::error_code ec;
        const bool exists = fs::is_regular_file(f, ec);
        Value data = exists ? load_toml(f) : e.header;
        Changes c;
        merge(data, e.keys, force, "", c);
        if (!e.rows.empty())
            merge_row(data, e, force, c);
        if (exists && c.added.empty() && c.forced.empty()) {
            t.left++;
            continue;
        }
        if (!exists) {
            t.created++;
            t.lines.push_back("created " + e.file);
        } else {
            if (!c.added.empty()) {
                t.added++;
                t.lines.push_back("added " + e.file + ": " + join(c.added));
            }
            if (!c.forced.empty()) {
                t.forced++;
                t.lines.push_back("forced " + e.file + ": " + join(c.forced));
            }
        }
        if (write) {
            fs::create_directories(f.parent_path());
            save_toml(f, sorted(data));
        }
    }
    return t;
}

}  // namespace mc2vr::assets::bootstrap
