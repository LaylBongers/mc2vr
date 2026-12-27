#include "assets/animation_table.hpp"

#include "assets/ucfx.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

AnimationTable AnimationTable::read(const Bytes &file)
{
    std::vector<Chunk> roots = ucfx_read(file, false);
    auto chunk = [&](const char *tag) -> const Chunk * {
        for (const Chunk &c : roots)
            if (c.tag == tag)
                return &c;
        return nullptr;
    };
    const Chunk *info = chunk("INFO"), *type = chunk("TYPE"), *valu = chunk("VALU");
    if (!info || !type || !valu)
        throw FormatError("AnimationTable: expected INFO, TYPE, VALU chunks");
    Reader ri(info->data);
    ri.u16();
    std::uint16_t ncol = ri.u16(), nrow = ri.u16();
    AnimationTable t;
    Reader rt(type->data);
    for (std::uint16_t c = 0; c < ncol; c++) {
        Column col;
        for (std::uint8_t ch; (ch = rt.u8()) != 0;)
            col.name += char(ch);
        col.type = rt.u16();
        t.columns.push_back(std::move(col));
    }
    if (valu->data.size() != std::size_t(ncol) * nrow * 4)
        throw FormatError("AnimationTable: VALU holds " + std::to_string(valu->data.size()) + " bytes for " +
                          std::to_string(nrow) + " x " + std::to_string(ncol) + " cells");
    Reader rv(valu->data);
    for (std::uint16_t r = 0; r < nrow; r++) {
        std::vector<std::uint32_t> row(ncol);
        for (std::uint32_t &v : row)
            v = rv.u32();
        t.rows.push_back(std::move(row));
    }
    if (const Chunk *a = chunk("ASTO"))
        t.asto = a->data;
    return t;
}

int AnimationTable::column(std::string_view name) const
{
    for (std::size_t i = 0; i < columns.size(); i++)
        if (columns[i].name == name)
            return int(i);
    return -1;
}

int AnimationTable::find_best(const std::vector<std::pair<int, std::uint32_t>> &key) const
{
    if (rows.empty())
        return -1;
    const std::vector<std::uint32_t> &any = rows.front();
    int best = -1, best_score = -1;
    for (std::size_t r = 1; r < rows.size(); r++) {
        int score = 0;
        bool ok = true;
        for (const auto &[col, v] : key) {
            std::uint32_t x = rows[r][std::size_t(col)];
            if (x == v)
                score += 2;
            else if (x == any[std::size_t(col)])
                score += 1;
            else {
                ok = false;
                break;
            }
        }
        if (ok && score > best_score) {
            best = int(r);
            best_score = score;
        }
    }
    return best;
}

int AnimationTable::find_best(const std::vector<std::pair<std::string, std::uint32_t>> &key) const
{
    std::vector<std::pair<int, std::uint32_t>> k;
    for (const auto &[name, v] : key) {
        int c = column(name);
        if (c < 0)
            throw FormatError("AnimationTable: no column " + name);
        k.emplace_back(c, v);
    }
    return find_best(k);
}

std::uint32_t AnimationTable::cell(int row, std::string_view name) const
{
    int c = column(name);
    if (c < 0 || row < 0 || std::size_t(row) >= rows.size())
        throw FormatError("AnimationTable: no cell " + std::string(name) + " in row " + std::to_string(row));
    return rows[std::size_t(row)][std::size_t(c)];
}

SeatClip seat_clip(const AnimationTable &actions, const AnimationTable &vehicles, std::uint32_t vehicle_class,
                   std::uint32_t vehicle_name, std::uint32_t seat, std::uint32_t action)
{
    SeatClip out;
    int a = actions.find_best(std::vector<std::pair<std::string, std::uint32_t>>{
        {"Stance", STANCE_IN_VEHICLE}, {"Seat", seat}, {"Action", action}});
    if (a < 0)
        return out;
    out.handle = actions.cell(a, "AnimationHandles");
    out.own = actions.cell(a, "Seat") == seat && actions.cell(a, "Action") == action;
    int v = vehicles.find_best(std::vector<std::pair<std::string, std::uint32_t>>{
        {"Handle", out.handle}, {"VehicleClass", vehicle_class}, {"VehicleName", vehicle_name}, {"SeatName", seat}});
    if (v < 0)
        return out;
    out.clip = vehicles.cell(v, "Animation");
    out.fallback = false;
    return out;
}

std::optional<AnimationTable> find_animation_table(const WadReader &wad, std::uint32_t name)
{
    std::optional<Bytes> f = wad.find_file(name, TYPE_ANIMATION_TABLE);
    if (!f)
        return std::nullopt;
    return AnimationTable::read(*f);
}

}  // namespace mc2vr::assets
