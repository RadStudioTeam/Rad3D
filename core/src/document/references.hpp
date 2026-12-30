// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/document.hpp>
#include <memory>
#include <span>
#include <set>
#include <tuple>
#include <functional>
#include <limits>

namespace rad3d::refs {
// Private full-replay controls. No caller receives a mutable intermediate model.
struct Replay {
    std::function<bool()> cancelled;
    std::size_t byteLimit=std::numeric_limits<std::size_t>::max(), peakBytes=0;
    std::vector<int> affected;
    int failed=0;
    double resolveMs=0, graphMs=0, geometryMs=0;
    bool update(Document& doc,const Feature& feature,std::string& error) {
        affected.clear();
        peakBytes=0; failed=0;
        resolveMs=graphMs=geometryMs=0;
        return doc.updateRecipe(feature.id,feature,error,this);
    }
};

struct Reference {
    int version=1;
    std::string document;
    std::vector<int> instancePath;
    Target target{};
    Role intent{};
    Quantity quantity{};
    size_t count=0;
    std::vector<Binding> members;
};

// A hit owns only its cache lifetime token. Neither token nor indices are serialized.
struct Hit { std::shared_ptr<const ModelScope> token; size_t index; };
struct Intent { Target target; Role role; Quantity quantity; size_t count; };
struct Result {
    Verdict verdict;
    std::string reason;
    std::vector<int> indices;
    std::vector<int> affected;
    std::vector<Origin> sources;
    std::vector<int> owners;
};
class Snapshot {
public:
    explicit Snapshot(const Document&,bool reverseTraversal=false);
    static bool sameDirection(const Profile& a,const Profile& b) {
        return a.closed()==b.closed() && (!a.closed() || Solid::winding(a)==Solid::winding(b));
    }
    std::vector<Hit> hits(Target,int owner,Role) const;
    std::vector<Binding> bindSelections(const Document&,Target,int owner,std::span<const int>) const;
    Reference capture(const Document&,Intent,std::span<const Hit>) const;
    Result resolve(const Document&,const Reference&) const;
    Result inspect(const Document&,const Reference&) const;
private:
    friend class Repair;
    struct Entry { Target target; int index; Binding binding; int owner=0; };
    std::shared_ptr<const ModelScope> token;
    std::vector<Entry> entries;
    std::set<int> unsupported;
    std::vector<std::vector<Origin>> splitCorners;
    std::set<std::uint64_t> overlapping;
    struct Block { std::vector<Origin> incident; Target kind; Verdict reason; };
    std::vector<Block> blocked;
    std::set<Origin> branched;
};
}

namespace rad3d::refs {
enum class Recovery { Reselect, AdjustParameter, RebuildUpstream, Unsupported };
struct Option {
    int index;
    Binding binding;
    std::string exclusion;
    std::shared_ptr<const ModelScope> token;
};
struct Diagnosis {
    ModelScope scope;
    int feature=0, body=0;
    size_t slot=0;
    Target target{};
    Verdict reason=Verdict::Unsupported;
    Recovery recovery=Recovery::Unsupported;
    std::string detail;
    std::vector<int> blocked;
    std::vector<Option> options;
};
struct Selection {
    int feature,body;
    size_t slot;
    int index;
    Origin expected;
    std::shared_ptr<const ModelScope> token;
    std::optional<double> value;
    bool explicitRebind=false;
};

// Each instance owns a single immutable input snapshot and at most one preview.
class Repair {
public:
    explicit Repair(const Document&,size_t slot=0);
    // Fork the immutable diagnosis only. Each preview has its own lifetime.
    Repair(const Repair& from):diagnostic(from.diagnostic),prefix(from.prefix),matches(from.matches),
        generation(from.generation),original(from.original),closed(from.closed) {}
    Repair& operator=(const Repair&)=delete;
    const Diagnosis& diagnosis() const { return diagnostic; }
    const Document& upstream() const { return *prefix; }
    void selectSlot(size_t);
    const Document& preview(const Document&,const Selection&);
    bool confirm(Document&);
    void cancel();
private:
    bool current(const Document&) const;
    Diagnosis diagnostic;
    std::shared_ptr<Document> prefix;
    std::vector<std::vector<int>> matches;
    std::optional<Document> candidate;
    std::uint64_t generation;
    int original=0;
    bool closed=false;
};
}
