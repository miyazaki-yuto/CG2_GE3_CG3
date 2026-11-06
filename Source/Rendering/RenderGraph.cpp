#include "RenderGraph.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <stdexcept>
#include <numeric>
namespace Rendering {
ResourceId RenderGraph::Import(Resource resource) {
    if (resource.name.empty())
        throw std::invalid_argument("Resource name is empty.");
    for (const auto& r : resources_)
        if (r.name == resource.name ||
            (r.native && resource.native && r.native.Get() == resource.native.Get()))
            throw std::invalid_argument("Duplicate resource import: " + resource.name);
    compiled_ = false;
    resources_.push_back(std::move(resource));
    return static_cast<ResourceId>(resources_.size() - 1);
}
ResourceId RenderGraph::Token(const std::string& name, bool initialized) {
    Resource r;
    r.name = name;
    r.initialized = initialized;
    return Import(std::move(r));
}
void RenderGraph::AddPass(Pass pass) {
    compiled_ = false;
    passes_.push_back(std::move(pass));
}
bool RenderGraph::Compile(std::string& error) {
    compiled_ = false;
    order_.clear();
    statistics_.clear();
    const auto fail = [&](const std::string& message) {
        error = message;
        return false;
    };
    if (passes_.size() > 256)
        return fail("Render graph exceeds 256 passes.");
    std::map<std::string, uint32_t> names;
    std::vector<std::set<uint32_t>> edges(passes_.size());
    for (uint32_t i = 0; i < passes_.size(); ++i) {
        const auto& p = passes_[i];
        if (p.name.empty() || !names.emplace(p.name, i).second)
            return fail("Duplicate/empty pass name: " + p.name);
        if (!p.execute)
            return fail("Pass has no execution callback: " + p.name);
    }
    std::vector<uint32_t> declared(passes_.size());
    std::iota(declared.begin(), declared.end(), 0u);
    std::stable_sort(declared.begin(), declared.end(),
                     [&](auto a, auto b) { return passes_[a].stage < passes_[b].stage; });
    // Stage boundaries are contracts: opaque output precedes post-processing/UI.
    for (size_t i = 1; i < declared.size(); ++i)
        if (passes_[declared[i - 1]].stage != passes_[declared[i]].stage) {
            const auto current = passes_[declared[i]].stage,
                       previous = passes_[declared[i - 1]].stage;
            for (auto a : declared)
                if (passes_[a].stage == previous)
                    for (auto b : declared)
                        if (passes_[b].stage == current)
                            edges[a].insert(b);
        }
    for (uint32_t i = 0; i < passes_.size(); ++i)
        for (const auto& dependency : passes_[i].after) {
            auto found = names.find(dependency);
            if (found == names.end())
                return fail(passes_[i].name + ": unknown dependency: " + dependency);
            edges[found->second].insert(i);
        }
    for (ResourceId resource = 0; resource < resources_.size(); ++resource)
        if (!resources_[resource].initialized) {
            uint32_t producer = ~0u;
            for (auto i : declared)
                for (const auto& use : passes_[i].resources)
                    if (use.resource == resource && use.access != Access::Read && producer == ~0u)
                        producer = i;
            if (producer != ~0u)
                for (auto i : declared) {
                    if (i == producer)
                        break;
                    for (const auto& use : passes_[i].resources)
                        if (use.resource == resource && use.access != Access::Write)
                            edges[producer].insert(i);
                }
        }
    {
        std::vector<uint32_t> indegree(passes_.size()), schedule;
        for (const auto& list : edges)
            for (auto to : list)
                ++indegree[to];
        while (schedule.size() < passes_.size()) {
            auto found = std::find_if(declared.begin(), declared.end(), [&](auto i) {
                return !indegree[i] &&
                       std::find(schedule.begin(), schedule.end(), i) == schedule.end();
            });
            if (found == declared.end())
                return fail(
                    "Render graph contains a cyclic dependency or a producer in a later stage.");
            auto i = *found;
            schedule.push_back(i);
            for (auto to : edges[i])
                --indegree[to];
        }
        declared = std::move(schedule);
    }
    struct Hazard {
        int writer = -1;
        std::set<uint32_t> readers;
        bool initialized = false;
    };
    std::vector<Hazard> hazards(resources_.size());
    for (size_t i = 0; i < resources_.size(); ++i)
        hazards[i].initialized = resources_[i].initialized;
    for (auto index : declared) {
        const auto& p = passes_[index];
        std::set<ResourceId> used;
        for (const auto& use : p.resources) {
            if (use.resource >= resources_.size())
                return fail(p.name + ": unknown resource handle.");
            if (!used.insert(use.resource).second)
                return fail(p.name + ": resource declared more than once; use ReadWrite for UAV.");
            const UINT state = static_cast<UINT>(use.state);
            const UINT writes = D3D12_RESOURCE_STATE_RENDER_TARGET |
                                D3D12_RESOURCE_STATE_UNORDERED_ACCESS |
                                D3D12_RESOURCE_STATE_DEPTH_WRITE | D3D12_RESOURCE_STATE_COPY_DEST |
                                D3D12_RESOURCE_STATE_RESOLVE_DEST | D3D12_RESOURCE_STATE_STREAM_OUT;
            const UINT writeBits = state & writes;
            if (writeBits && ((writeBits & (writeBits - 1)) || (state & ~writes)))
                return fail(p.name + ": incompatible resource state flags.");
            if (use.access == Access::Read && writeBits)
                return fail(p.name + ": read access declares a write state.");
            if (use.access == Access::ReadWrite &&
                use.state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
                return fail(p.name + ": ReadWrite requires UAV state.");
            auto& h = hazards[use.resource];
            if (use.access != Access::Write && !h.initialized)
                return fail(p.name + ": read before production: " + resources_[use.resource].name);
            if (h.writer >= 0)
                edges[static_cast<size_t>(h.writer)].insert(index);
            if (use.access != Access::Read) {
                for (auto reader : h.readers)
                    if (reader != index)
                        edges[reader].insert(index);
                h.readers.clear();
                h.writer = static_cast<int>(index);
                h.initialized = true;
            } else
                h.readers.insert(index);
        }
        for (const auto& dependency : p.after) {
            auto found = names.find(dependency);
            if (found == names.end())
                return fail(p.name + ": unknown dependency: " + dependency);
            edges[found->second].insert(index);
        }
    }
    std::vector<uint32_t> degree(passes_.size());
    for (const auto& list : edges)
        for (auto to : list)
            ++degree[to];
    while (order_.size() < passes_.size()) {
        auto found = std::find_if(declared.begin(), declared.end(), [&](auto id) {
            return degree[id] == 0 && std::find(order_.begin(), order_.end(), id) == order_.end();
        });
        if (found == declared.end()) {
            order_.clear();
            return fail("Render graph contains a cyclic dependency.");
        }
        const auto id = *found;
        order_.push_back(id);
        for (auto next : edges[id])
            --degree[next];
    }
    compiled_ = true;
    error.clear();
    return true;
}
bool RenderGraph::Execute(ID3D12GraphicsCommandList* commands, std::string& error,
                          ID3D12QueryHeap* queries, ID3D12Resource* readback) {
    if (!compiled_ && !Compile(error))
        return false;
    if (!commands) {
        error = "Render graph requires a command list.";
        return false;
    }
    std::vector<D3D12_RESOURCE_STATES> states;
    for (const auto& r : resources_)
        states.push_back(r.initial);
    std::vector<bool> uavWrites(resources_.size(), false);
    statistics_.clear();
    const auto transition = [&](ResourceId id, D3D12_RESOURCE_STATES state) {
        const auto& r = resources_[id];
        if (r.native) {
            D3D12_RESOURCE_BARRIER b{};
            if (states[id] != state) {
                b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b.Transition = {r.native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, states[id],
                                state};
                commands->ResourceBarrier(1, &b);
                uavWrites[id] = false;
            } else if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS && uavWrites[id]) {
                b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                b.UAV.pResource = r.native.Get();
                commands->ResourceBarrier(1, &b);
                uavWrites[id] = false;
            }
        }
        states[id] = state;
    };
    try {
        for (size_t i = 0; i < order_.size(); ++i) {
            const auto& p = passes_[order_[i]];
            for (const auto& use : p.resources)
                transition(use.resource, use.state);
            if (queries)
                commands->EndQuery(queries, D3D12_QUERY_TYPE_TIMESTAMP, static_cast<UINT>(i * 2));
            const auto start = std::chrono::steady_clock::now();
            p.execute(commands);
            statistics_.push_back(
                {p.name,
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                     .count(),
                 -1});
            if (queries)
                commands->EndQuery(queries, D3D12_QUERY_TYPE_TIMESTAMP,
                                   static_cast<UINT>(i * 2 + 1));
            for (const auto& use : p.resources)
                if (use.access != Access::Read &&
                    use.state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
                    uavWrites[use.resource] = true;
        }
        for (ResourceId id = 0; id < resources_.size(); ++id)
            transition(id, resources_[id].final);
        if (queries && readback && !order_.empty())
            commands->ResolveQueryData(queries, D3D12_QUERY_TYPE_TIMESTAMP, 0,
                                       static_cast<UINT>(order_.size() * 2), readback, 0);
    } catch (const std::exception& e) {
        for (ResourceId id = 0; id < resources_.size(); ++id)
            transition(id, resources_[id].final);
        error = e.what();
        return false;
    }
    error.clear();
    return true;
}
} // namespace Rendering
