#pragma once
#include <rad3d/features.hpp>
#include <rad3d/dependencies.hpp>
#include <rad3d/sketch.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rad3d {
struct Body {
    int id;
    std::wstring name;
    Solid solid;
    bool visible = true;
    // R20 appearance metadata: sRGB "#RRGGBB" and base material name. These
    // are non-geometric; direct edits do not detach feature history and are
    // preserved across parametric rebuilds.
    std::string color="#4A90D9";
    std::string material="ABS";
};
struct FeatureHistory {
    std::vector<Feature> list;
    std::vector<Body> baseBodies;
    std::vector<Sketch> baseSketches;
    int baseNextId=1;
    int baseNextSketchId=1;
    int nextFeatureId=1;
    bool detached=false;
    std::string detachReason;
    bool needsRebuild=false;
};
class Document {
public:
    Document();
    using Bodies = std::vector<Body>;
    using Sketches = std::vector<Sketch>;
    const std::string& documentId() const { return identity; }
    std::uint64_t revision() const { return rev; }
    const Sketches& sketches() const { return drawings; }
    const Sketch& sketch(int id) const;
    int nextSketchId() const { return serial; }
    int putSketch(Sketch sketch,bool independent=false);
    int copySketch(int id,bool independent=false);
    void removeSketch(int id,bool independent=false);
    int formSketch(Sketch sketch,Solid solid,std::wstring name,int cutTarget=0);
    // Adds the sketch to the document hidden and fuses the tool into target in
    // the same undo step. The target must be visible and remain a larger solid.
    int mergeSketch(Sketch sketch,Solid tool,int target);
    const Bodies& bodies() const { return current; }
    const Body& get(int id) const;
    int add(std::wstring name, Solid solid);
    int append(std::wstring name, std::vector<Solid> shapes);
    static Document restore(Bodies bodies,int nextId,Sketches sketches={},int nextSketch=1,
                            std::string documentId={},std::uint64_t revision=0);
    int nextBodyId() const { return nextId; }
    void rename(int id, std::wstring name);
    void setAppearance(int id,std::string color,std::string material);
    void toggle(int id);
    void remove(int id);
    // Shows exactly the listed bodies/sketches and hides the rest in one
    // undoable commit (used for isolate / restore visibility).
    void setVisibilities(const std::vector<int>& visibleBodies,const std::vector<int>& visibleSketches);
    void combine(int target, int tool, BooleanOp op, bool keep);
    int apply(int id,const ToolParams&);
    void cutProfile(int target,const Solid& cutter);
    bool canUndo() const { return !past.empty(); }
    bool canRedo() const { return !future.empty(); }
    // Undo/redo history is bounded by both step count (default 50) and a
    // conservative payload estimate (default 128 MiB). At least one undo or
    // redo snapshot is kept when trimming the byte budget.
    void setHistoryBudget(std::size_t maxSteps,std::size_t maxBytes);
    std::size_t historySteps() const { return past.size()+future.size(); }
    std::size_t historyBytes() const { return historyMemory; }
    std::size_t historyStepLimit() const { return historyMaxSteps; }
    std::size_t historyByteLimit() const { return historyMaxBytes; }
    void undo();
    void redo();
    // ---- Parametric feature history (R18) ----
    const FeatureHistory& featureHistory() const { return features; }
    // Throws before publishing a stale shape. Internal diagnostic archives
    // remain writable through files::save for recovery and repair.
    void requireDeliverableHistory() const;
    bool hasFeatureHistory() const { return !features.list.empty(); }
    // Read-only snapshot of feature inputs/outputs and diagnostics. Duplicate
    // sketch uses within one feature produce one edge.
    DependencyGraph dependencyGraph() const;
    const Feature& feature(int id) const;
    // Capture geometric edge fingerprints for one-based topology indices.
    std::vector<EdgeReference> captureEdgeReferences(int bodyId,const std::vector<int>& elements) const;
    // Apply and record a sketch-based feature. Throws without changing the
    // document on geometry/reference failure. Returns the result body id.
    int applySketchFeature(const SketchFeatureRequest& request);
    // Sweeps one closed contour along one chain in a separate sketch.
    int applySweepFeature(int section,int contour,int path,int chain);
    // Adds a parametric two-section loft between one closed region of each
    // sketch and returns the new body id. Each region must be a single closed
    // contour without holes; the two sections must be compatible (two circles
    // or two closed chains with the same edge count).
    int applyLoftFeature(int sketchA,int profileA,int sketchB,int profileB);
    // Apply a tool operation and record it (fillet/chamfer/shell use stable
    // edge references; copy/array/move/rotate/mirror are replayed as-is).
    int applyToolFeature(int target,const ToolParams& tool);
    // Rebuild all recorded features from the captured base with `updated`
    // replacing the feature of the same id. Returns true on success. On failure
    // the current model is kept, broken/error are recorded in the history, and
    // `error` explains which feature failed. `updated.id` must match.
    bool updateFeature(int id,const Feature& updated,std::string& error);
    // Rebuild using the stored recipe (e.g. retry/reselect or after a feature
    // sketch was edited). Same failure semantics as updateFeature.
    bool rebuildFeatureHistory(std::string& error);
    bool updateFeatureSketch(const Sketch& replacement,std::string& error);
    // Binds a sketch's optional datum or face support against the current
    // bodies (used by editor put commands before the sketch is stored).
    // Datum support canonicalizes the base plane; face support binds to the
    // exact one-based face index and captures its plane and anchor. Returns
    // false with an explanation when the body/face is missing or non-planar.
    bool bindSketchSupport(Sketch& sketch,std::string& error) const;
    // Relocates an already-bound datum or face sketch against the current
    // bodies using its captured fingerprint. Diagnostics and tests use this;
    // editor commands bind a new attachment with bindSketchSupport.
    bool resolveSketchSupport(Sketch& sketch,std::string& error) const;
    // Replaces an existing sketch (or creates one when id==0).  When
    // rebuildIfReferenced is set, every feature referencing the sketch is
    // replayed in the same undo step.  On failure the document is unchanged.
    bool replaceSketch(const Sketch& replacement,bool rebuildIfReferenced,std::string& error);
    // Used by the persistence layer after open() to restore a saved feature
    // history. Does not change revision or create an undo step.
    void setFeatureHistory(FeatureHistory history);
private:
    int applyProfilePair(FeatureKind kind,int sketchA,int profileA,int sketchB,int profileB);
    struct Snapshot { Bodies bodies; Sketches sketches; FeatureHistory features; std::size_t bytes=0; };
    void commit(Bodies next);
    void commit(Bodies next,Sketches sketches);
    void trimHistory();
    static std::size_t estimate(const Bodies&,const Sketches&);
    std::string identity;
    std::uint64_t rev=0;
    std::size_t historyMaxSteps=50;
    std::size_t historyMaxBytes=128ull*1024*1024;
    std::size_t historyMemory=0;
    int serial=1;
    Sketches drawings;
    int nextId = 1;
    Bodies current;
    std::vector<Snapshot> past, future;
    FeatureHistory features;
    void markDetachedIfActive(const char* reason);
    bool rebuildFeatureRecipe(std::vector<Feature> recipe,bool storeBroken,std::string& error,const Sketch* replacement=nullptr);
    bool resolveSketchSupport(const Bodies& bodies,Sketch& sketch,std::string& error) const;
    bool refreshSketchSupports(const Bodies& bodies,Sketches& sketches,bool allowMissing,std::string& error) const;
};
}
