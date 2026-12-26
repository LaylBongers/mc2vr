// The editor registry (docs/editor.md): asset kind -> editor factory, with a fallback for kinds
// without their own editor, so every asset can be opened. GTK-free: the app instantiates it with
// a factory making the editor widget (app/editors.cpp); tests with any callable.
#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace mc2vr::editor {

template <class Factory>
class EditorRegistry {
public:
    void add(const std::string &kind, Factory f) { by_kind_[kind] = std::move(f); }
    void set_fallback(Factory f)
    {
        fallback_ = std::move(f);
        has_fallback_ = true;
    }
    bool has(const std::string &kind) const { return by_kind_.count(kind) != 0; }
    // The kind's factory, else the fallback (std::out_of_range if neither).
    const Factory &find(const std::string &kind) const
    {
        auto it = by_kind_.find(kind);
        if (it != by_kind_.end())
            return it->second;
        if (!has_fallback_)
            throw std::out_of_range("no editor for kind " + kind);
        return fallback_;
    }
    std::vector<std::string> kinds() const
    {
        std::vector<std::string> out;
        for (const auto &[k, f] : by_kind_)
            out.push_back(k);
        return out;
    }

private:
    std::map<std::string, Factory> by_kind_;
    Factory fallback_{};
    bool has_fallback_ = false;
};

}  // namespace mc2vr::editor
