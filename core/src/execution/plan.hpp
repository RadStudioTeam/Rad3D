// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/document.hpp>
#include <variant>
#include <span>
#include <string_view>

namespace rad3d::tx {
using Id=std::uint64_t;
enum class Unit { None, Millimetres };
enum class Op { Extrude, Circle, Through };
enum class Product { Body, Sketch, ChangedBody };
enum class Code { Ok, Unknown, Denied, Unavailable, Invalid, Version, Stale, Limit,
                  Source, Geometry, Cancelled, History, Allocation, Timeout, Conflict, Closed, Busy };
enum class Phase { Query, Plan, Preview, Publish };
struct Error {
    Code code=Code::Ok;
    std::string_view slot{};
    size_t step=0;
    Phase phase=Phase::Plan;
    explicit operator bool() const { return code!=Code::Ok; }
};
struct Grant {
    Id caller;
    int sketch,body; // zero means no read permission in this namespace
    bool createBody,editBody;
    Id generation=1,edit=1;
    std::shared_ptr<const int> issuer{};
    bool operator==(const Grant&) const = default;
};
struct Baseline {
    ModelScope scope;
    Id diagnostics,savedRevision;
    std::string savedId;
    size_t steps,bytes;
    bool operator==(const Baseline&) const = default;
};
struct Access {
    static Baseline baseline(const Document& d) {
        return {d.scope(),d.diagnosticGeneration,d.savedRevision,d.savedId,d.historyMaxSteps,d.historyMaxBytes};
    }
private:
    friend class Engine;
    static bool reserve(Document& d,size_t bytes) { return d.reservePublication(bytes); }
    static void publish(Document& d,Document&& w,size_t bytes) noexcept { d.publish(std::move(w),bytes); }
    static void isolate(Document& d,int body) { d.isolateOperand(body); }
    static Document working(const Document& d);
public:
    static size_t bytes(const Document& d) { return d.estimate(d.current,d.drawings); }
    static bool unsupported(const Document& d) { return d.opaqueExtensions || d.features.detached; }
};
template<class T>
bool sameHandle(const std::shared_ptr<T>& a,const std::shared_ptr<T>& b) noexcept {
    return a && a==b && !a.owner_before(b) && !b.owner_before(a);
}
struct Ticket; // Host-issued, immutable and scoped to one query. Never serialized.
using Proof=std::shared_ptr<const Ticket>;
struct Offer {
    Proof ticket;
    int owner=0;
    Error error{};
    Baseline base{};
    refs::Role role{};
    Unit unit=Unit::Millimetres;
    int version=1;
};
enum class Encoding { Region, WholeSketch, Cell };
struct Extrude { double length; Encoding encoding=Encoding::Region; bool operator==(const Extrude&) const = default; };
struct Circle { double u,v,diameter; bool operator==(const Circle&) const = default; };
struct Through {
    Id plan;
    std::string input;
    int target,direction;
    bool operator==(const Through&) const = default;
};
struct Step {
    Op op;
    std::string name;
    std::variant<Extrude,Circle,Through> args;
    int version=1;
    bool operator==(const Step&) const = default;
};
struct Plan {
    Id request;
    Proof ticket;
    std::vector<Step> steps;
    int protocol=1;
    Unit unit=Unit::Millimetres;
    bool operator==(const Plan&) const = default;
};
constexpr size_t maxPlanBytes=65536;
struct Command {
    Op op;
    int version;
    Product output;
    refs::Role reads;
    bool writesTarget;
    Error (&check)(const Plan&,size_t,int);
};
std::span<const Command> commands();
Offer query(const Document&,Grant,Op);
size_t planBytes(const Plan&);
Error validate(const Document&,Grant,const Offer&,const Plan&);
struct Selection { Error error; int index; };
bool verifyCaps(const Document&,int body);
Selection resolve(const Document&,Grant,const Proof&);
}
