#include "assets/layer.hpp"

#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "assets/toml_writer.hpp"

namespace mc2vr::assets {

const Value *value_at(const Value &root, const KeyPath &path)
{
    const Value *v = &root;
    for (const std::string &k : path) {
        v = v->get(k);
        if (!v)
            return nullptr;
    }
    return v;
}

void set_value_at(Value &root, const KeyPath &path, Value v)
{
    if (path.empty())
        throw ValueError("set: an empty key path");
    Value *t = &root;
    for (std::size_t i = 0; i + 1 < path.size(); i++) {
        if (!t->is_table())
            throw ValueError("set: " + (i ? path[i - 1] : std::string("the root")) + " is not a table");
        Value *next = t->get(path[i]);
        if (!next) {
            t->set(path[i], Value::make_table());
            next = t->get(path[i]);
        }
        t = next;
    }
    if (!t->is_table())
        throw ValueError("set: " + (path.size() > 1 ? path[path.size() - 2] : std::string("the root")) + " is not a table");
    t->set(path.back(), std::move(v));
}

bool erase_value_at(Value &root, const KeyPath &path)
{
    if (path.empty())
        return false;
    KeyPath parent(path.begin(), path.end() - 1);
    Value *t = const_cast<Value *>(value_at(root, parent));
    if (!t || !t->is_table())
        return false;
    for (auto it = t->table.begin(); it != t->table.end(); ++it)
        if (it->first == path.back()) {
            t->table.erase(it);
            return true;
        }
    return false;
}

namespace {

// Writes `text` as the file, replacing it in one step.
void replace_file(const fs::path &path, const std::string &text)
{
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f)
            throw Error(tmp.string() + ": can't write");
        f.write(text.data(), std::streamsize(text.size()));
        if (!f)
            throw Error(tmp.string() + ": write failed");
    }
    // replace the file in one step (a crash leaves the old or the new file, never half of one)
    std::error_code ec;
#ifdef _WIN32
    // explicit: rename over an existing file must replace it, whatever the C++ runtime's rename does
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        ec = std::error_code(int(GetLastError()), std::system_category());
#else
    fs::rename(tmp, path, ec);
#endif
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw Error(path.string() + ": can't replace: " + ec.message());
    }
}

}  // namespace

void save_toml(const fs::path &path, const Value &root)
{
    replace_file(path, write_toml(root));
}

Layer::Layer(Assets &assets, std::string file) : assets_(&assets), file_(std::move(file))
{
    const Asset *a = assets.by_file(file_);
    if (!a)
        throw AssetError(file_ + ": not an asset file of " + assets.dir().string());
    data_ = a->data;
    std::error_code ec;
    if (fs::exists(path(), ec))
        baseline_ = sorted(load_toml(path()));
    dirty_ = !baseline_ || !identical(sorted(data_), *baseline_);
}

const Asset &Layer::asset() const
{
    return *assets_->by_file(file_);
}

void Layer::commit(Value next)
{
    assets_->set_data(file_, next);   // refuses a kind change before anything is committed
    data_ = std::move(next);
    dirty_ = !baseline_ || !identical(sorted(data_), *baseline_);
}

void Layer::set(const KeyPath &path, Value v)
{
    Value next = data_;
    set_value_at(next, path, std::move(v));
    commit(std::move(next));
}

bool Layer::erase(const KeyPath &path)
{
    Value next = data_;
    if (!erase_value_at(next, path))
        return false;
    commit(std::move(next));
    return true;
}

void Layer::replace(Value data)
{
    commit(std::move(data));
}

void Layer::save()
{
    std::string text = write_toml(data_);
    Value back = parse_toml(text, file_);
    if (!identical(back, sorted(data_)))
        throw Error(file_ + ": the canonical text doesn't read back as the layer (writer bug); not saved");
    std::error_code ec;
    fs::create_directories(path().parent_path(), ec);
    replace_file(path(), text);
    baseline_ = back;
    commit(std::move(back));
}

void Layer::revert()
{
    if (!baseline_)
        throw AssetError(file_ + ": a new file, not saved yet: nothing to revert to");
    baseline_ = sorted(load_toml(path()));
    commit(*baseline_);
}

}  // namespace mc2vr::assets
