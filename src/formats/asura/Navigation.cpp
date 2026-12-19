#include "formats/asura/Navigation.hpp"

#include "core/BinaryReader.hpp"

#include <format>

namespace jddvd::asura {

NavGraph decodeNAV1(std::uint32_t version, std::span<const std::byte> payload) {
    if (version < 4 || version > 8) throw ParseError(std::format("NAV1: version {} (the loader reads 4..8)", version));
    BinaryReader r(payload);
    NavGraph g;
    g.version = version;
    const std::uint32_t count = r.u32();
    g.recordCount = r.u32();
    const std::size_t nodeSize = version < 5 ? 0x20 : 0x24;
    if (std::uint64_t{count} * nodeSize > r.remaining()) throw ParseError(std::format("NAV1: {} nodes do not fit {} bytes", count, r.remaining()));
    g.nodes.resize(count);
    std::vector<std::uint32_t> linkCounts(count), listCounts(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& n = g.nodes[i];
        for (auto& v : n.position) v = r.f32();
        n.radius = r.f32();
        (void)r.u32();
        linkCounts[i] = r.u32();
        (void)r.u32();
        listCounts[i] = r.u32();
        if (nodeSize == 0x24) n.flags = r.u32();
    }
    if (std::uint64_t{g.recordCount} * 20 > r.remaining())
        throw ParseError(std::format("NAV1: {} records do not fit {} bytes", g.recordCount, r.remaining()));
    g.records.resize(g.recordCount);
    for (auto& rec : g.records)
        for (auto& v : rec) v = r.u32();
    std::uint64_t totalLinks = 0, totalList = 0;
    if (version >= 8) {
        totalLinks = r.u32();
        totalList = r.u32();
    }
    std::uint64_t links = 0, list = 0;
    for (std::size_t i = 0; i < count; ++i) {
        auto& n = g.nodes[i];
        if (std::uint64_t{linkCounts[i]} * 8 + std::uint64_t{listCounts[i]} * 2 > r.remaining())
            throw ParseError(std::format("NAV1: node {}'s {} links and {} list entries do not fit {} bytes", i, linkCounts[i], listCounts[i], r.remaining()));
        n.links.resize(linkCounts[i]);
        for (auto& l : n.links) {
            l.node = r.u16();
            l.b = r.u16();
            if (version < 6) l.b = 0;
            l.c = r.u32();
        }
        n.list.resize(listCounts[i]);
        for (auto& v : n.list) v = r.u16();
        links += linkCounts[i];
        list += listCounts[i];
    }
    if (version >= 8 && (links != totalLinks || list != totalList))
        throw ParseError(std::format("NAV1: pools of {} links and {} list entries, nodes hold {} and {}", totalLinks, totalList, links, list));
    if (count != 0) {
        const std::size_t entry = version < 7 ? 0x20 : 12;
        const std::uint64_t need = 0x18 + std::uint64_t{count - 1} * entry;
        if (need > r.remaining()) throw ParseError(std::format("NAV1: the tree ({} bytes) does not fit {} bytes", need, r.remaining()));
        for (auto& w : g.treeHeader) w = r.u32();
        if (version >= 7) {
            g.tree.resize(count - 1);
            for (auto& t : g.tree)
                for (auto& w : t) w = r.u32();
        } else {
            r.skip(static_cast<std::size_t>(std::uint64_t{count - 1} * entry));
        }
    }
    if (r.remaining() != 0) throw ParseError(std::format("NAV1: {} bytes left over", r.remaining()));
    for (const auto& n : g.nodes)
        for (const auto& l : n.links)
            if (l.node >= count) ++g.badLinks;
    return g;
}

} // namespace jddvd::asura
