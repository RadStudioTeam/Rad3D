#include <rad3d/dependencies.hpp>

#include <algorithm>

namespace rad3d {

namespace {
bool contains(const std::vector<int>& ids,int id) {
    return std::find(ids.begin(),ids.end(),id)!=ids.end();
}
}

std::vector<int> DependencyGraph::affectedFeatures(DependencyKind kind,int id) const {
    std::vector<int> sketches,bodies,features;
    if (kind==DependencyKind::Sketch) sketches.push_back(id);
    else if (kind==DependencyKind::Body) bodies.push_back(id);
    else features.push_back(id);

    auto addUnique=[](std::vector<int>& values,int value) {
        if (!contains(values,value)) values.push_back(value);
    };
    // Feature nodes are emitted in replay order by dependencyGraph(). One
    // ascending pass is intentional: an earlier in-place feature is not
    // re-executed because a later feature changed its shared body.
    for (const auto& node:nodes) {
        if (node.kind!=DependencyKind::Feature) continue;
        bool affected=contains(features,node.id);
        if (!affected) {
            for (const auto& edge:edges) {
                if (edge.from!=DependencyKind::Feature || edge.fromId!=node.id) continue;
                if (edge.relation==DependencyRelation::UsesSketch &&
                    contains(sketches,edge.toId)) { affected=true; break; }
                if (edge.relation==DependencyRelation::TargetsBody &&
                    contains(bodies,edge.toId)) { affected=true; break; }
            }
        }
        if (!affected) continue;
        addUnique(features,node.id);
        for (const auto& edge:edges) {
            if (edge.from!=DependencyKind::Feature || edge.fromId!=node.id) continue;
            if (edge.relation==DependencyRelation::ProducesBody) addUnique(bodies,edge.toId);
        }
        for (const auto& produced:nodes) {
            if (produced.kind==DependencyKind::Sketch && produced.producedByFeature==node.id)
                addUnique(sketches,produced.id);
        }
    }

    std::vector<int> result;
    for (const auto& node:nodes)
        if (node.kind==DependencyKind::Feature && contains(features,node.id))
            result.push_back(node.id);
    return result;
}

} // namespace rad3d
