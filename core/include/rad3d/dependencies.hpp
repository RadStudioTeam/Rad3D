// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rad3d {

// Read-only snapshot of the current object/feature dependencies. IDs follow
// the document's existing sketch, body and feature id spaces. Feature nodes
// are emitted in replay order; this query never mutates the document.
enum class DependencyKind { Sketch=0, Body=1, Feature=2 };
enum class DependencyRelation { UsesSketch=0, TargetsBody=1, ProducesBody=2 };

struct DependencyNode {
    DependencyKind kind=DependencyKind::Body;
    int id=0;
    int featureOrder=-1;         // zero-based position in featureHistory().list for Feature
    int producedByFeature=0;     // first feature id that created this body/sketch, or 0 for base/unknown
    bool broken=false;           // Feature only
    std::string error;           // UTF-8 feature diagnostic, empty unless broken
};

struct DependencyEdge {
    DependencyKind from=DependencyKind::Feature;
    int fromId=0;
    DependencyKind to=DependencyKind::Sketch;
    int toId=0;
    DependencyRelation relation=DependencyRelation::UsesSketch;
};

struct ModelScope {
    std::string document;
    std::uint64_t session=0;
    std::uint64_t revision=0;
    bool operator==(const ModelScope&) const = default;
};

struct BodyUse {
    int body;
    int writer; // 0 for base geometry
    int consumer;
    bool operator==(const BodyUse&) const = default;
};

struct DependencyGraph {
    ModelScope scope;
    std::vector<BodyUse> inputs;
    std::uint64_t revision=0; // document revision this snapshot was taken at
    bool hasFeatureHistory=false;
    bool detached=false;
    bool needsRebuild=false;
    std::string detachReason;
    std::vector<DependencyNode> nodes;
    std::vector<DependencyEdge> edges;
    // Transitive downstream features for an input sketch/body or a feature,
    // returned in replay order. A feature is affected when one of its used
    // sketches or its target body is affected, or when the query starts at it;
    // an affected feature then marks its produced body/sketch as affected for
    // later features only (recipe order is part of the contract). A plain body
    // query therefore reports features that target/consume that body, not the
    // feature that originally produced it or earlier in-place features.
    std::vector<int> affectedFeatures(DependencyKind kind,int id) const;
};

} // namespace rad3d
