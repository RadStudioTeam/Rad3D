// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
#  define RAD3D_C_API __declspec(dllexport)
#else
#  define RAD3D_C_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rad3d_session rad3d_session;

RAD3D_C_API rad3d_session* rad3d_session_create(void);
RAD3D_C_API void rad3d_session_destroy(rad3d_session* session);
RAD3D_C_API const char* rad3d_last_error(void);
RAD3D_C_API uint64_t rad3d_revision(const rad3d_session* session);
RAD3D_C_API int rad3d_body_count(const rad3d_session* session);
RAD3D_C_API int rad3d_volume_mm3(const rad3d_session* session, double* result);
// Undo/redo history depth and conservative payload estimate. This is the
// same historyBytes() value used by the document history budget, exposed for
// memory attribution in long-running soak diagnostics.
RAD3D_C_API int rad3d_history_stats(const rad3d_session* session,
    int* steps, uint64_t* bytes);
// Visible triangles in mm, 9 XYZ floats per triangle. Copy before callback returns.
typedef void (*rad3d_mesh_sink)(void* context, const float* xyz, size_t triangle_count);
RAD3D_C_API int rad3d_mesh(const rad3d_session* session, rad3d_mesh_sink sink, void* context);
// Snapshot-local references. Each triangle has one face ID, each segment one
// edge ID. Zero means reference mesh. Buffers live only during the callback.
typedef struct { uint32_t body, element; } rad3d_ref;
typedef void (*rad3d_scene_sink)(void*, const float* xyz, const rad3d_ref* faces,
    size_t triangles, const float* endpoints, const rad3d_ref* edges, size_t segments);
RAD3D_C_API int rad3d_scene(const rad3d_session*, rad3d_scene_sink, void*);
// Finer viewport tessellation. Normals follow xyz order, zero for reference
// triangles without a CAD surface. Same lifetime and IDs as rad3d_scene.
typedef void (*rad3d_shaded_sink)(void*, const float* xyz, const rad3d_ref* faces,
    size_t triangles, const float* endpoints, const rad3d_ref* edges, size_t segments,
    const float* normals);
RAD3D_C_API int rad3d_shaded_scene(const rad3d_session*, rad3d_shaded_sink, void*);
// Same local IDs as rad3d_scene. Coordinates and lengths in mm, areas in mm².
enum rad3d_kind { RAD3D_FACE=0, RAD3D_EDGE=1, RAD3D_VERTEX=2 };
typedef struct {
    double position[3], normal[3]; // vertex or plane origin; zero normal for curved faces
    double size, diameter; // face area or edge length; diameter for full circles only
} rad3d_metric;
typedef void (*rad3d_metric_sink)(void*, int kind, rad3d_ref, const rad3d_metric*);
RAD3D_C_API int rad3d_metrics(const rad3d_session*, rad3d_metric_sink, void*);
RAD3D_C_API int rad3d_create_mounting_plate(rad3d_session* session);
enum rad3d_plate_action { RAD3D_BLANK=1, RAD3D_BORE=2, RAD3D_ROUND=3, RAD3D_UNDO=4, RAD3D_REDO=5 };
// Returns a separately owned candidate. Adopt on confirmation or destroy to cancel.
// Blank: L,W,H; bore: X,Y,diameter; round: radius. All values in mm.
RAD3D_C_API rad3d_session* rad3d_plate_next(const rad3d_session*, uint64_t base_revision,
    int action, double a, double b, double c);
RAD3D_C_API int rad3d_plate_stage(const rad3d_session*);
RAD3D_C_API int rad3d_can_redo(const rad3d_session*);
RAD3D_C_API int rad3d_can_undo(const rad3d_session*);
// Saving and exporting reject pending or broken feature histories before
// touching the destination. Opening diagnostic archives remains supported.
// UTF-8 paths. New files never overwrite. Updates check identity and disk revision.
RAD3D_C_API int rad3d_save_project(const rad3d_session*, const char* path, int create, uint64_t disk_revision);
// Borrowed UTF-8 identity. Copy before mutating or destroying the session.
RAD3D_C_API const char* rad3d_document_id(const rad3d_session* session);
// Create only. Returns a new owned session (destroy with rad3d_session_destroy)
// with an independent document ID. Null on failure. Never switches the source.
RAD3D_C_API rad3d_session* rad3d_save_independent_project(const rad3d_session* source,const char* path);
// Checkpoints are new files with a sibling .json. Neither write changes the live session.
// Supply the trusted original path to verify its baseline. NULL restores unsaved.
// independent=1 explicitly imports a validated snapshot with a fresh identity.
// Returns a newly owned session (destroy as for open_project), or NULL on failure.
RAD3D_C_API int rad3d_save_checkpoint(const rad3d_session*,const char* path);
RAD3D_C_API rad3d_session* rad3d_open_checkpoint(const char* path,const char* original_path,int independent);
RAD3D_C_API int rad3d_save_diagnostic_copy(const rad3d_session*,const char* path);
RAD3D_C_API rad3d_session* rad3d_open_project(const char* path);
// Imports STEP/STP solids (units converted by OCCT to mm) into a candidate
// copy of a general project. The source file is only read; the source session
// is unchanged. Returns null with rad3d_last_error() on failure.
RAD3D_C_API rad3d_session* rad3d_import_step(const rad3d_session* source,
    uint64_t revision, const char* path);
// Imports a binary/ASCII STL mesh as one mesh body into a candidate copy of a
// general project (millimetres). The source file is only read; the source
// session is unchanged. Returns null with rad3d_last_error() on failure.
RAD3D_C_API rad3d_session* rad3d_import_stl(const rad3d_session* source,
    uint64_t revision, const char* path);
RAD3D_C_API int rad3d_plate_values(const rad3d_session*, double values[7]);
// General feature editor. Sketch plane 0=XY,1=XZ,2=YZ,3=selected planar face.
// Profiles 0=rectangle (x,y,width,height),1=circle (x,y,diameter),2=closed
// chain of XY pairs. Operations: extrude, join, cut, through, revolve.
typedef struct {
    int operation, body, face, plane, profile, axis, copies;
    double amount, x, y, z;
} rad3d_edit;
enum rad3d_edit_operation {
    R3_NEW, R3_JOIN, R3_CUT, R3_THROUGH, R3_REVOLVE,
    R3_FILLET, R3_CHAMFER, R3_SHELL, R3_MOVE, R3_COPY, R3_ROTATE, R3_MIRROR, R3_ARRAY,
    R3_UPDATE, R3_HIDE, R3_UNDO, R3_REDO, R3_UNION, R3_SUBTRACT, R3_INTERSECT,
    R3_WIDTH, R3_HEIGHT, R3_DIAMETER,
    R3_PUSH_PULL, // body + planar face, signed amount in mm (+out, -in)
    R3_CIRCULAR, // axis through (x,y,z), signed step in degrees, copies includes source
    R3_MIRROR_COPY, // same plane as R3_MIRROR, retain source
    R3_ROTATE_EDGE, // body + one edge index in data, signed degrees
    // R3_LOFT / R3_SWEEP 仅作 rad3d_items 特征历史项标识：创建请分别调用
    // rad3d_loft_next / rad3d_sweep_next；rad3d_edit_next 收到二者会明确拒绝。
    // R3_UPDATE 支持 form=0/1/2 且非 ThroughCut 的 SketchForm（extent/角度，CutDepth 取负）
    // 以及 Fillet/Chamfer/PushPull 工具特征；失败返回 nullptr、源会话与撤销步数不变。
    R3_LOFT, // feature-history item only: two-section loft (use rad3d_loft_next)
    R3_SWEEP, R3_SPLIT, R3_OFFSET_FACES, R3_SCALE, R3_ALIGN
};
RAD3D_C_API rad3d_session* rad3d_edit_next(const rad3d_session*, uint64_t revision,
    rad3d_edit edit, const double* data, size_t count);
// Source sketch of a replayable linear extrusion, or zero.
RAD3D_C_API int rad3d_extrusion_sketch(const rad3d_session*, int feature);
typedef void (*rad3d_item_sink)(void*, int id, int body, int operation, double amount);
RAD3D_C_API int rad3d_items(const rad3d_session*, rad3d_item_sink, void*);
/* Borrowed thread-local UTF-8 JSON v1. Copy before querying again.
 * Submit one option's selection object, optionally adding a finite value.
 * Each preview attempt supersedes earlier previews of this source. Destroy
 * the returned session even after apply. It cannot be saved or exported.
 * apply returns 1 on success, 0 on rejection. Serialize access per session. */
RAD3D_C_API const char* rad3d_reference_diagnosis_json(const rad3d_session* source);
RAD3D_C_API rad3d_session* rad3d_rebind_preview(const rad3d_session* source, uint64_t revision, const char* selection_json);
RAD3D_C_API int rad3d_apply_rebind(rad3d_session* source, rad3d_session* preview);

// Read-only dependency graph snapshot as JSON: hasFeatureHistory/detached/
// needsRebuild/detachReason, nodes with kind/id/featureOrder/producedByFeature/
// broken/error, and edges with from/fromId/to/toId/relation.  The returned
// thread-local pointer is valid only until the next call; null with last_error
// on failure.  The graph is generated from the current document and does not
// change the document, history or file format.
RAD3D_C_API const char* rad3d_dependencies_json(const rad3d_session* session);
enum rad3d_dependency_kind { RAD3D_DEPENDENCY_SKETCH=0, RAD3D_DEPENDENCY_BODY=1, RAD3D_DEPENDENCY_FEATURE=2 };
// JSON int array of affected downstream feature ids in replay order for a
// sketch/body/feature (kind values above).  Uses the same rules as
// DependencyGraph::affectedFeatures; thread-local pointer, null with last_error
// for a null session or invalid kind.  Never mutates the document.
RAD3D_C_API const char* rad3d_affected_features_json(const rad3d_session* session, int kind, int id);
// 原地撤销/重做：返回 0 表示成功（空栈为安全 no-op，revision/历史不变），非 0 表示失败。
// rad3d_edit_next 的 R3_UNDO/R3_REDO 为候选式同语义入口：返回独立候选 session，
// 空栈同样返回未改变的候选（revision 与历史步数不变）。
RAD3D_C_API int rad3d_undo(rad3d_session* session);
RAD3D_C_API int rad3d_redo(rad3d_session* session);
RAD3D_C_API int rad3d_export(rad3d_session* session, const char* path, int format);

// format: 1 = STEP, 2 = STL. Return zero on success and a non-zero error code.


// Independent sketch objects for the iPad workspace.  The returned JSON is an
// array; every item has id, name, visible, feature, plane, profiles, constraints
// and read-only diagnostics remainingDof / overConstrained / violated (ids) /
// analysisFailed.  The pointer is owned by C API internal thread-local storage
// (do not free it) and is valid only until the next rad3d_sketches_json call.
// On success rad3d_last_error() is cleared to "".
RAD3D_C_API const char* rad3d_sketches_json(const rad3d_session* session);
// Applies one JSON sketch command and returns a separately owned candidate.
// The command is an object with an "action" field:
//   put        id (0 creates), name, visible, plane, profiles, constraints
//              (暂存语义：保留几何与约束残差，由快照 overConstrained/violated 标记；不做残差拒绝。
//               含未满足约束残差的草图在 rad3d_save_project 保存前会被预检拒绝并列出冲突约束 #id)
//   reshape    id, name, visible, plane, profiles, constraints (严格 constraints::check，失败列出冲突约束 #id)
//   delete     id
//   copy       id
//   rename     id, name
//   visibility id, visible
//   constraint id, constraint (same object shape as the snapshot)
//   dimension  id, contour, edge, value (adds or updates a driving dimension)
//   move       id, contour, vertex, u, v
//   movePoints id, points:[{contour, vertex, u, v}, ...] (constraints::movePoints 单次同步多点求解，一次撤销)
//   extend     id, contours:[ci] (或 contour), vertex (开放轮廓首端点 0 或末端点 chain.size())
//              或 id, contour/contours:[ci], edge, extendEnd (可选 bool，默认 true；直接指定链段索引与延末端)
//   arcDimension id, contour, edge, field, value
//              (field 精确小写取值："radius" 半径 mm / "sweep" 圆心角 0<deg<360 / "arcLength" 弧长 mm；其他字段名拒绝)
//   lineDirection id, contour, edge, value (直线方向角，相对草图 +X 轴的角度制数值，固定起点与长度旋转终点)
//   erase      id, contour, edge 或 id, picks:[{kind:"edge"|"circle"|"vertex",contour,index}]
//              (picks 若提供必须是非空数组；circle 仅接受圆轮廓，edge 须 chain 索引在界内，
//               vertex 仅接受 index==0 的独立点 standalonePoint；拒绝空选择/越界/无变化删除)
//   trim       id, contours (one index), edge, u, v (hit) or id, path:[[u,v],...]
//   offsetEdge id, contours (one index), edge, value (signed mm, left of edge)
//   offset     id, contours, value (signed mm)
//   rotate     id, contours, u, v (pivot), value (signed degrees, in place)
//   mirror     id, contours, u, v (axis point), value (degrees from U)
//   linearPattern   id, contours, u, v (step), count (2..100 including source)
//   circularPattern id, contours, u, v (center), value (step degrees), count
//   Both patterns accept total:true for full span. +/-360 closes without duplicate.
//   Linear adds optional count2 (1 disables), u2, v2, total2 for direction 2.
//   linked:true records a pattern. Supply patternId and original contours to
//   edit its parameters. Instances are derived and cannot be changed directly.
//   unlinkPattern id, patternId keeps all contours as independent geometry.
//   removeConstraint id, constraintId
// 通用约定：JSON 几何数值须有限且 |v| <= 1000000；对修改现有草图的非 put 编辑命令（move/movePoints/
// dimension/constraint/removeConstraint/erase/extend/arcDimension/lineDirection/trim/offset 等），
// 若结果草图与原文档完全等价，返回未提交的候选 session（不新增撤销、revision 与历史步数不变）。
// All actions honour the supplied base revision.  Null returns on failure;
// rad3d_last_error explains why and the source session is unchanged.
RAD3D_C_API rad3d_session* rad3d_sketch_next(const rad3d_session* source,
    uint64_t revision, const char* json);
// Samples the shared interpolating spline through `count` full plane points
// (start, interior knots, end; count >= 3). A closed spline repeats its first
// point as the last point. Writes UV pairs to out_uv (capacity in points) and
// returns the number of points written, or 0 for invalid input/capacity.
RAD3D_C_API int rad3d_spline_samples_v1(const double* uv, int count, int closed,
    int per_span, double* out_uv, int capacity_points);
// Solve a centripetal natural cubic. uv has count pairs, arms has 2*count
// pairs (incoming, outgoing), pinned has count bytes. Pinned arms are
// inputs. Returns 1 on success. classify only reads arms and writes pinned.
RAD3D_C_API int rad3d_spline_fit_v1(const double* uv, int count, double* arms,
    unsigned char* pinned, int classify);
// Mode-aware spline sampling. Kind 3 selects a clamped degree <=4 B-spline. `kind` is 0 = interpolating, 1 = fit (cubic
// Hermite chain), 2 = control (N-degree Bezier; a two-point control spline
// with handles is preliminary Hermite). `uv` contains the full point list,
// `handles` contains two [in, out] control points per point for fit/handle mode.
// Returns the number of UV points written (0 on invalid input/capacity).
RAD3D_C_API int rad3d_spline_samples_v2(const double* uv, int count,
    const double* handles, int handle_count, int kind, int per_span,
    double* out_uv, int capacity_points);
// Forms a solid from an existing sketch without creating a duplicate sketch.
// operation: 0 new body, 1 merge, 2 depth cut, 3 through cut.
// form: 0 extrude, 1 revolve.  target_body is ignored for a new body.
// Zero-based outer contour, excluding its direct children. -1 preserves whole-sketch behavior.
RAD3D_C_API rad3d_session* rad3d_sketch_form_region(const rad3d_session* source,
    uint64_t revision, int sketch, int operation, int form, double amount,
    int reverse, int target_body, int contour);
RAD3D_C_API rad3d_session* rad3d_sketch_form(const rad3d_session* source,
    uint64_t revision, int sketch, int operation, int form, double amount,
    int reverse, int target_body);
// Single sweep. Picks are zero-based contours, ordered section then continuous path.
RAD3D_C_API rad3d_session* rad3d_sweep_next(const rad3d_session* source,
    uint64_t revision, int section, int contour, int path, int chain);
// Two-section loft between one closed region (zero-based contour index) from
// each sketch. Adds a parametric feature and one new body; revision guards the
// source session. Returns null and sets rad3d_last_error on failure.
RAD3D_C_API rad3d_session* rad3d_loft_next(const rad3d_session* source,
    uint64_t revision, int sketch_a, int profile_a, int sketch_b, int profile_b);

#ifdef __cplusplus
}
#endif
