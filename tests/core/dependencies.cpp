#include <rad3d/c_api.h>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>

#include <rapidjson/document.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using namespace rad3d;

namespace {

int passed = 0;
constexpr double kPi = std::numbers::pi;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAIL: " + what);
    ++passed;
    std::cout << "PASS " << what << std::endl;
}

bool near(double a, double b, double tolerance = 1e-5) {
    return std::abs(a - b) <= tolerance;
}

Sketch rectSketch(double z, UV a, UV b) {
    Sketch sketch;
    sketch.name = L"矩形";
    sketch.plane = Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
    sketch.profiles = {Profile::rectangle(a, b)};
    return sketch;
}

Sketch circleSketch(double z, UV center, double radius) {
    Sketch sketch;
    sketch.name = L"圆";
    sketch.plane = Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
    sketch.profiles = {Profile::circle(center, radius)};
    return sketch;
}

const DependencyNode* findNode(const DependencyGraph& graph, DependencyKind kind, int id) {
    for (const auto& node : graph.nodes)
        if (node.kind == kind && node.id == id) return &node;
    return nullptr;
}

int countEdges(const DependencyGraph& graph, DependencyKind from, int fromId,
               DependencyKind to, int toId, DependencyRelation relation) {
    int count = 0;
    for (const auto& edge : graph.edges)
        if (edge.from == from && edge.fromId == fromId && edge.to == to &&
            edge.toId == toId && edge.relation == relation) ++count;
    return count;
}

bool sameIds(const std::vector<int>& ids, const std::vector<int>& expected) {
    return ids == expected;
}

int verticalEdge(const Solid& solid, double x, double y, double length) {
    for (int i = 1; i <= solid.edgeCount(); ++i) {
        const EdgeFingerprint fp = solid.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - x) > 1e-3 || std::abs(fp.start.y - y) > 1e-3 ||
            std::abs(fp.end.x - x) > 1e-3 || std::abs(fp.end.y - y) > 1e-3) continue;
        if (near(std::abs(fp.end.z - fp.start.z), length, 1e-3)) return i;
    }
    return 0;
}

struct TempDir {
    files::Path path;
    TempDir() {
        path = std::filesystem::temp_directory_path() /
            ("rad3d-dependencies-" + std::to_string(
                static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void verifyFeatureGraph() {
    Document doc;
    SketchFeatureRequest extrude;
    extrude.sketch = rectSketch(0, {0, 0}, {20, 20});
    extrude.operation = FeatureOp::NewBody;
    extrude.form = 0;
    extrude.extent = 10;
    extrude.name = L"方块";
    const int body = doc.applySketchFeature(extrude);

    ToolParams fillet;
    fillet.kind = ToolKind::Fillet;
    fillet.value = 2;
    fillet.count = 2;
    fillet.axis = 2;
    const int edge = verticalEdge(doc.get(body).solid, 0, 0, 10);
    check(edge > 0, "dependency fixture: vertical edge available for fillet");
    fillet.elements = {edge};
    doc.applyToolFeature(body, fillet);

    SketchFeatureRequest cut;
    cut.sketch = circleSketch(10, {10, 10}, 3);
    cut.operation = FeatureOp::ThroughCut;
    cut.targetBodyId = body;
    cut.name = L"通孔";
    doc.applySketchFeature(cut);

    Sketch independent;
    independent.name = L"独立草图";
    independent.plane = Plane::base(0);
    independent.profiles = {Profile::circle({40, 10}, 2)};
    const int extraSketch = doc.putSketch(independent, true);

    const DependencyGraph graph = doc.dependencyGraph();
    check(graph.revision == doc.revision() &&
          graph.hasFeatureHistory && !graph.detached && !graph.needsRebuild &&
          graph.detachReason.empty(),
          "dependency graph: revision and clean history flags are reported");
    check(graph.nodes.size() == 7 && graph.edges.size() == 7,
          "dependency graph: 3 sketches + 1 body + 3 features and 7 unique edges");

    const DependencyNode* bodyNode = findNode(graph, DependencyKind::Body, body);
    check(bodyNode && bodyNode->producedByFeature == 1 && bodyNode->featureOrder == -1,
          "dependency graph: body node records first producing feature");
    const DependencyNode* sketch1 = findNode(graph, DependencyKind::Sketch, 1);
    const DependencyNode* sketch2 = findNode(graph, DependencyKind::Sketch, 2);
    const DependencyNode* extra = findNode(graph, DependencyKind::Sketch, extraSketch);
    check(sketch1 && sketch1->producedByFeature == 1 &&
          sketch2 && sketch2->producedByFeature == 3 &&
          extra && extra->producedByFeature == 0,
          "dependency graph: feature-created sketches record their producer; independent sketch keeps zero");
    const DependencyNode* feature1 = findNode(graph, DependencyKind::Feature, 1);
    const DependencyNode* feature2 = findNode(graph, DependencyKind::Feature, 2);
    const DependencyNode* feature3 = findNode(graph, DependencyKind::Feature, 3);
    check(feature1 && feature1->featureOrder == 0 && !feature1->broken &&
          feature2 && feature2->featureOrder == 1 && !feature2->broken &&
          feature3 && feature3->featureOrder == 2 && !feature3->broken,
          "dependency graph: feature nodes keep replay order and clean diagnostics");
    check(countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, 1,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 2, DependencyKind::Body, body,
                     DependencyRelation::TargetsBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 2, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Sketch, 2,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Body, body,
                     DependencyRelation::TargetsBody) == 1 &&
          countEdges(graph, DependencyKind::Feature, 3, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1,
          "dependency graph: uses-sketch, target-body and produced-body edges match the recipe");
    check(sameIds(graph.affectedFeatures(DependencyKind::Sketch, 1), {1, 2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Sketch, 2), {3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Sketch, extraSketch), {}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Body, body), {2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature, 2), {2, 3}) &&
          sameIds(graph.affectedFeatures(DependencyKind::Feature, 3), {3}),
          "dependency graph: transitive affected-feature query covers sketch, body and feature starts");

    TempDir temp;
    const files::Path file = temp.path / "dependencies.rad3d";
    files::save(doc, file);
    Document reopened = files::open(file);
    const DependencyGraph reopenedGraph = reopened.dependencyGraph();
    check(reopenedGraph.nodes.size() == graph.nodes.size() &&
          reopenedGraph.edges.size() == graph.edges.size() &&
          findNode(reopenedGraph, DependencyKind::Body, body) &&
          findNode(reopenedGraph, DependencyKind::Body, body)->producedByFeature == 1 &&
          countEdges(reopenedGraph, DependencyKind::Feature, 3, DependencyKind::Sketch, 2,
                     DependencyRelation::UsesSketch) == 1,
          "dependency graph: saved project reopens with the same nodes, order and edges");

    // Pending edit and failed rebuild are visible diagnostics without mutating
    // the graph query itself.
    Sketch edited = doc.sketch(1);
    edited.profiles[0] = Profile::rectangle({0, 0}, {30, 20});
    doc.putSketch(edited);
    const DependencyGraph pending = doc.dependencyGraph();
    check(pending.revision == doc.revision() &&
          pending.needsRebuild && !pending.detached &&
          pending.nodes.size() == graph.nodes.size(),
          "dependency graph: pending sketch edit sets needsRebuild without dropping edges");

    Feature badFillet = doc.feature(2);
    badFillet.tool.value = 1000;
    std::string error;
    check(!doc.updateFeature(2, badFillet, error) && !error.empty(),
          "dependency fixture: oversized fillet rebuild fails and stores broken feature");
    const DependencyGraph broken = doc.dependencyGraph();
    const DependencyNode* brokenNode = findNode(broken, DependencyKind::Feature, 2);
    const DependencyNode* stillFeature3 = findNode(broken, DependencyKind::Feature, 3);
    check(brokenNode && brokenNode->broken && brokenNode->error == doc.feature(2).error &&
          !brokenNode->error.empty() &&
          stillFeature3 && !stillFeature3->broken &&
          findNode(broken, DependencyKind::Feature, 1) &&
          !findNode(broken, DependencyKind::Feature, 1)->broken &&
          broken.needsRebuild,
          "dependency graph: broken feature exposes its id, UTF-8 error and leaves later feature unflagged");
}

void verifyLoftEdgesAndEmptyGraph() {
    Document empty;
    const DependencyGraph none = empty.dependencyGraph();
    check(!none.hasFeatureHistory && none.nodes.empty() && none.edges.empty(),
          "dependency graph: empty document returns an empty read-only graph");

    Document doc;
    Sketch a = circleSketch(0, {0, 0}, 5);
    a.name = L"截面 A";
    Sketch b = circleSketch(10, {0, 0}, 5);
    b.name = L"截面 B";
    const int idA = doc.putSketch(a, true);
    const int idB = doc.putSketch(b, true);
    const int body = doc.applyLoftFeature(idA, 0, idB, 0);
    const DependencyGraph graph = doc.dependencyGraph();
    const DependencyNode* loft = findNode(graph, DependencyKind::Feature, 1);
    check(loft && loft->featureOrder == 0 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, idA,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Sketch, idB,
                     DependencyRelation::UsesSketch) == 1 &&
          countEdges(graph, DependencyKind::Feature, 1, DependencyKind::Body, body,
                     DependencyRelation::ProducesBody) == 1 &&
          near(doc.get(body).solid.metrics().volume_mm3, 250 * kPi, 0.1),
          "dependency graph: loft has two sketch inputs and one produced-body edge");
}

void verifyDependencyCAbi() {
    rad3d_session* base = rad3d_session_create();
    check(base != nullptr, "dependency C ABI: session created");
    rad3d_edit edit{};
    edit.operation = R3_NEW;
    edit.profile = 0;
    edit.plane = 0;
    edit.amount = 10;
    const double data[4] = {0, 0, 20, 10};
    rad3d_session* session = rad3d_edit_next(base, rad3d_revision(base), edit, data, 4);
    check(session != nullptr, "dependency C ABI: extrusion session created");
    if (!session) {
        rad3d_session_destroy(base);
        return;
    }
    const char* text = rad3d_dependencies_json(session);
    rapidjson::Document json;
    if (text) json.Parse(text);
    check(text && !json.HasParseError() && json.IsObject() &&
          json.HasMember("revision") && json["revision"].IsUint64() &&
          json["revision"].GetUint64() == rad3d_revision(session) &&
          json.HasMember("hasFeatureHistory") && json["hasFeatureHistory"].IsBool() &&
          json["hasFeatureHistory"].GetBool() &&
          json.HasMember("detached") && !json["detached"].GetBool() &&
          json.HasMember("needsRebuild") && json["needsRebuild"].IsBool() &&
          json.HasMember("nodes") && json["nodes"].IsArray() &&
          json["nodes"].Size() == 3 &&
          json.HasMember("edges") && json["edges"].IsArray() &&
          json["edges"].Size() == 2,
          "dependency C ABI: JSON reports one sketch/body/feature node and two edges");
    if (json.IsObject() && json.HasMember("nodes") && json["nodes"].IsArray() &&
        json["nodes"].Size() == 3) {
        bool foundFeature = false, foundBody = false, foundSketch = false;
        for (const auto& node : json["nodes"].GetArray()) {
            if (!node.IsObject() || !node.HasMember("kind") || !node["kind"].IsString()) continue;
            const std::string kind = node["kind"].GetString();
            if (kind == "feature")
                foundFeature = node["id"].GetInt() == 1 &&
                    node["featureOrder"].GetInt() == 0 &&
                    !node["broken"].GetBool() && std::string(node["error"].GetString()).empty();
            else if (kind == "body")
                foundBody = node["id"].GetInt() == 1 &&
                    node["producedByFeature"].GetInt() == 1;
            else if (kind == "sketch")
                foundSketch = node["id"].GetInt() == 1 &&
                    node["producedByFeature"].GetInt() == 1;
        }
        check(foundFeature && foundBody && foundSketch,
              "dependency C ABI: node kinds/ids/order/producer/diagnostics are encoded");
    } else {
        check(false, "dependency C ABI: node shape parseable");
    }
    if (json.IsObject() && json.HasMember("edges") && json["edges"].IsArray()) {
        bool uses = false, produces = false;
        for (const auto& edge : json["edges"].GetArray()) {
            if (!edge.IsObject()) continue;
            const std::string relation = edge["relation"].GetString();
            if (relation == "uses_sketch" && edge["fromId"].GetInt() == 1 &&
                edge["toId"].GetInt() == 1) uses = true;
            if (relation == "produces_body" && edge["fromId"].GetInt() == 1 &&
                edge["toId"].GetInt() == 1) produces = true;
        }
        check(uses && produces,
              "dependency C ABI: uses_sketch and produces_body edges are encoded");
    }
    check(rad3d_dependencies_json(nullptr) == nullptr &&
          std::string(rad3d_last_error()).find("依赖图") != std::string::npos,
          "dependency C ABI: null session is rejected with an error");
    const char* again = rad3d_dependencies_json(session);
    check(again != nullptr && std::string(rad3d_last_error()).empty(),
          "dependency C ABI: successful call clears the previous error");
    const char* fromSketch = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_SKETCH, 1);
    const std::string sketchAffected = fromSketch ? fromSketch : "";
    const char* fromFeature = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_FEATURE, 1);
    const std::string featureAffected = fromFeature ? fromFeature : "";
    const char* fromBody = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_BODY, 1);
    const std::string bodyAffected = fromBody ? fromBody : "";
    check(sketchAffected == "[1]" && featureAffected == "[1]" && bodyAffected == "[]",
          "dependency C ABI: affected-feature query returns replay-ordered ids for sketch/feature and empty for produced-only body");
    check(rad3d_affected_features_json(session, 99, 1) == nullptr &&
          !std::string(rad3d_last_error()).empty(),
          "dependency C ABI: invalid dependency kind is rejected");
    check(rad3d_affected_features_json(nullptr, RAD3D_DEPENDENCY_SKETCH, 1) == nullptr &&
          !std::string(rad3d_last_error()).empty(),
          "dependency C ABI: null session is rejected by affected-feature query");
    const char* finalSketch = rad3d_affected_features_json(session, RAD3D_DEPENDENCY_SKETCH, 1);
    check(finalSketch != nullptr && std::string(rad3d_last_error()).empty(),
          "dependency C ABI: affected-feature success clears the previous error");
    rad3d_session_destroy(session);
    rad3d_session_destroy(base);
}

} // namespace

int main() {
    try {
        verifyFeatureGraph();
        verifyLoftEdgesAndEmptyGraph();
        verifyDependencyCAbi();
        std::cout << "PASS dependencyGraph featureNodes=3 edges=7 pending=1 broken=1 "
                     "loftInputs=2 saved=1 empty=1 cAbi=1 affected=1" << std::endl;
        std::cout << "dependencyGraph assertions=" << passed << std::endl;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
