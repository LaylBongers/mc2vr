#include "assets/names.hpp"

#include <fstream>
#include <sstream>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

void NameTable::add(std::string_view name)
{
    // 8 hex digits stand for a hash whose name is unknown (`hash_of`): no name to add
    if (!name.empty() && !is_hex8(name))
        names_.emplace(name_hash(name), std::string(name));
}

void NameTable::add(std::uint32_t hash, std::string name)
{
    if (!name.empty())
        names_.emplace(hash, std::move(name));
}

void NameTable::add_all(const std::map<std::uint32_t, std::string> &names)
{
    for (const auto &[h, n] : names)
        add(h, n);
}

void NameTable::read(const std::filesystem::path &file)
{
    std::ifstream f(file);
    if (!f)
        return;
    auto trim = [](std::string s) {
        std::size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    std::string line;
    if (file.extension() == ".csv") {
        // the `name` column (no quoted commas in our tables)
        auto split = [](const std::string &l) {
            std::vector<std::string> out;
            std::stringstream ss(l);
            std::string cell;
            while (std::getline(ss, cell, ','))
                out.push_back(cell);
            return out;
        };
        if (!std::getline(f, line))
            return;
        std::vector<std::string> head = split(trim(line));
        std::size_t col = head.size();
        for (std::size_t i = 0; i < head.size(); i++)
            if (head[i] == "name")
                col = i;
        if (col == head.size())
            return;
        while (std::getline(f, line)) {
            std::vector<std::string> cells = split(trim(line));
            if (col < cells.size())
                add(trim(cells[col]));
        }
        return;
    }
    while (std::getline(f, line)) {
        if (std::size_t hash = line.find('#'); hash != std::string::npos)
            line.erase(hash);
        line = trim(line);
        if (!line.empty() && line[0] == '!')   // a confirmed name: read like the others
            line.erase(0, 1);
        add(line);
    }
}

const std::string *NameTable::find(std::uint32_t hash) const
{
    auto it = names_.find(hash);
    return it == names_.end() ? nullptr : &it->second;
}

std::string NameTable::label(std::uint32_t hash) const
{
    const std::string *n = find(hash);
    return n ? *n + " (" + hex8(hash) + ")" : hex8(hash);
}

std::string NameTable::label(std::string_view text) const
{
    if (!is_hex8(text))
        return std::string(text);
    std::uint32_t h = hash_of(text);
    return find(h) ? label(h) : std::string(text);
}

}  // namespace mc2vr::assets
