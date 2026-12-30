// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#import "Rad3DCoreBridge.h"
#include <rad3d/c_api.h>
#include <vector>

static NSError *Rad3DError(void) {
    const char *raw = rad3d_last_error();
    NSString *message = (raw ? [NSString stringWithUTF8String:raw] : nil) ?: @"Geometry operation failed";
    return [NSError errorWithDomain:@"com.rad3d.core" code:1 userInfo:@{NSLocalizedDescriptionKey: message}];
}

@implementation Rad3DCoreBridge { rad3d_session *_session; }
- (instancetype)init { if ((self = [super init])) _session = rad3d_session_create(); return self; }
- (void)dealloc { rad3d_session_destroy(_session); }
- (BOOL)createMountingPlate:(NSError **)error { if (!rad3d_create_mounting_plate(_session)) return YES; if (error) *error = Rad3DError(); return NO; }
- (NSInteger)bodyCount { return rad3d_body_count(_session); }
- (NSInteger)stage { return rad3d_plate_stage(_session); }
- (BOOL)canRedo { return rad3d_can_redo(_session); }
- (BOOL)canUndo { return rad3d_can_undo(_session); }
- (NSArray<NSNumber *> *)plateValues {
    double values[7];
    int count = rad3d_plate_values(_session,values);
    NSMutableArray *result = [NSMutableArray array];
    for (int i=0;i<count;++i) [result addObject:@(values[i])];
    return result;
}
- (BOOL)saveCheckpoint:(NSString *)path error:(NSError **)error {
    if (!rad3d_save_checkpoint(_session,path.UTF8String)) return YES;
    if (error) *error = Rad3DError();
    return NO;
}
- (BOOL)saveDiagnosticCopy:(NSString *)path error:(NSError **)error {
    if (!rad3d_save_diagnostic_copy(_session,path.UTF8String)) return YES;
    if (error) *error = Rad3DError();
    return NO;
}
- (Rad3DCoreBridge *)openCheckpoint:(NSString *)path error:(NSError **)error {
    auto opened = rad3d_open_checkpoint(path.UTF8String,nullptr,0);
    if (opened) return [[Rad3DCoreBridge alloc] initWithSession:opened];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)openProject:(NSString *)path error:(NSError **)error {
    auto opened = rad3d_open_project(path.UTF8String);
    if (opened) return [[Rad3DCoreBridge alloc] initWithSession:opened];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)importSTEP:(NSString *)path revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_import_step(_session,revision,path.UTF8String);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)importSTL:(NSString *)path revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_import_stl(_session,revision,path.UTF8String);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (NSString *)documentID {
    const char *identity = rad3d_document_id(_session);
    return identity ? [NSString stringWithUTF8String:identity] : @"";
}
- (Rad3DCoreBridge *)saveIndependentProject:(NSString *)path error:(NSError **)error {
    auto copy = rad3d_save_independent_project(_session,path.UTF8String);
    if (copy) return [[Rad3DCoreBridge alloc] initWithSession:copy];
    if (error) *error = Rad3DError();
    return nil;
}
- (BOOL)saveProject:(NSString *)path create:(BOOL)create revision:(uint64_t)revision error:(NSError **)error {
    if (!rad3d_save_project(_session,path.UTF8String,create,revision)) return YES;
    if (error) *error = Rad3DError();
    return NO;
}
- (BOOL)exportProject:(NSString *)path format:(int)format error:(NSError **)error {
    if (!rad3d_export(_session,path.UTF8String,format)) return YES;
    if (error) *error = Rad3DError();
    return NO;
}
- (instancetype)initWithSession:(rad3d_session *)session {
    if ((self = [super init])) _session = session;
    return self;
}
- (Rad3DCoreBridge *)candidate:(NSInteger)action revision:(uint64_t)revision
                           a:(double)a b:(double)b c:(double)c error:(NSError **)error {
    auto candidate = rad3d_plate_next(_session,revision,(int)action,a,b,c);
    if (candidate) return [[Rad3DCoreBridge alloc] initWithSession:candidate];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)edit:(rad3d_edit)edit revision:(uint64_t)revision
                   values:(NSArray<NSNumber *> *)values error:(NSError **)error {
    std::vector<double> args;
    for (NSNumber *n in values) args.push_back(n.doubleValue);
    auto next=rad3d_edit_next(_session,revision,edit,args.data(),args.size());
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error=Rad3DError();
    return nil;
}
- (NSArray<NSArray<NSNumber *> *> *)itemsWithError:(NSError **)error {
    NSMutableArray *rows=[NSMutableArray array];
    struct Items { rad3d_session *session; NSMutableArray *rows; } items{_session,rows};
    auto add=[](void *ctx,int idNumber,int body,int op,double value) {
        auto& output=*static_cast<Items *>(ctx);
        int sketch=(op==R3_NEW || op==R3_JOIN) ? rad3d_extrusion_sketch(output.session,idNumber) : 0;
        [output.rows addObject:@[@(idNumber),@(body),@(op),@(value),@(sketch)]];
    };
    if (!rad3d_items(_session,add,&items)) return rows;
    if (error) *error=Rad3DError();
    return nil;
}
- (NSData *)meshWithError:(NSError **)error {
    NSMutableData *data = [NSMutableData data];
    auto copy = [](void *context, const float *xyz, size_t count) {
        if (count) [(__bridge NSMutableData *)context appendBytes:xyz length:count * 9 * sizeof(float)];
    };
    if (!rad3d_mesh(_session, copy, (__bridge void *)data)) return data;
    if (error) *error = Rad3DError();
    return nil;
}
- (NSDictionary<NSString *, NSData *> *)sceneWithError:(NSError **)error {
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    auto copy = [](void *context, const float *xyz, const rad3d_ref *faces, size_t n,
                   const float *ends, const rad3d_ref *edges, size_t m, const float *normals) {
        NSMutableDictionary *data = (__bridge NSMutableDictionary *)context;
        data[@"normals"] = [NSData dataWithBytes:normals length:n*9*sizeof(float)];
        data[@"vertices"] = [NSData dataWithBytes:xyz length:n*9*sizeof(float)];
        data[@"faces"] = [NSData dataWithBytes:faces length:n*sizeof(rad3d_ref)];
        data[@"segments"] = [NSData dataWithBytes:ends length:m*6*sizeof(float)];
        data[@"edges"] = [NSData dataWithBytes:edges length:m*sizeof(rad3d_ref)];
    };
    NSMutableData *metrics = [NSMutableData data];
    auto measure = [](void *context, int kind, rad3d_ref ref, const rad3d_metric *m) {
        Rad3DMetric record = {ref.body,ref.element,kind,
            m->position[0],m->position[1],m->position[2],
            m->normal[0],m->normal[1],m->normal[2],m->size,m->diameter};
        [(__bridge NSMutableData *)context appendBytes:&record length:sizeof(record)];
    };
    if (!rad3d_shaded_scene(_session,copy,(__bridge void *)result) &&
        !rad3d_metrics(_session,measure,(__bridge void *)metrics)) {
        result[@"metrics"] = metrics;
        return result;
    }
    if (error) *error = Rad3DError();
    return nil;
}
- (NSNumber *)volumeWithError:(NSError **)error {
    double volume;
    if (!rad3d_volume_mm3(_session, &volume)) return @(volume);
    if (error) *error = Rad3DError();
    return nil;
}
- (NSString *)sketchesJSONWithError:(NSError **)error {
    const char *json = rad3d_sketches_json(_session);
    if (!json) {
        if (error) *error = Rad3DError();
        return nil;
    }
    return [NSString stringWithUTF8String:json];
}
- (NSString *)referenceDiagnosisWithError:(NSError **)error {
    const char *json = rad3d_reference_diagnosis_json(_session);
    if (json) return [NSString stringWithUTF8String:json];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)rebindPreview:(NSString *)json revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_rebind_preview(_session, revision, json.UTF8String);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (BOOL)applyRebind:(Rad3DCoreBridge *)preview error:(NSError **)error {
    if (preview && rad3d_apply_rebind(_session, preview->_session)) return YES;
    if (error) *error = Rad3DError();
    return NO;
}
- (NSString *)dependenciesJSONWithError:(NSError **)error {
    const char *json = rad3d_dependencies_json(_session);
    if (!json) {
        if (error) *error = Rad3DError();
        return nil;
    }
    return [NSString stringWithUTF8String:json];
}
- (NSString *)affectedFeaturesJSONForKind:(NSInteger)kind id:(NSInteger)id
                                    error:(NSError **)error {
    const char *json = rad3d_affected_features_json(_session, (int)kind, (int)id);
    if (!json) {
        if (error) *error = Rad3DError();
        return nil;
    }
    return [NSString stringWithUTF8String:json];
}
- (Rad3DCoreBridge *)sketchCommand:(NSString *)json revision:(uint64_t)revision
                              error:(NSError **)error {
    auto next = rad3d_sketch_next(_session,revision,json.UTF8String);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)formSketch:(NSInteger)sketch contour:(NSInteger)contour operation:(NSInteger)operation
                           form:(NSInteger)form amount:(double)amount
                        reverse:(BOOL)reverse body:(NSInteger)body
                       revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_sketch_form_region(_session,revision,(int)sketch,(int)operation,
                                  (int)form,amount,reverse?1:0,(int)body,(int)contour);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)loftFromSketch:(NSInteger)sketchA profile:(NSInteger)profileA
                               sketch:(NSInteger)sketchB profile:(NSInteger)profileB
                             revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_loft_next(_session,revision,(int)sketchA,(int)profileA,
                                (int)sketchB,(int)profileB);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (Rad3DCoreBridge *)sweepFromSketch:(NSInteger)sketchA profile:(NSInteger)profileA
                               sketch:(NSInteger)sketchB profile:(NSInteger)profileB
                             revision:(uint64_t)revision error:(NSError **)error {
    auto next = rad3d_sweep_next(_session,revision,(int)sketchA,(int)profileA,
                                (int)sketchB,(int)profileB);
    if (next) return [[Rad3DCoreBridge alloc] initWithSession:next];
    if (error) *error = Rad3DError();
    return nil;
}
- (unsigned long long)revision { return rad3d_revision(_session); }
- (NSInteger)historySteps {
    int steps = 0;
    rad3d_history_stats(_session, &steps, nullptr);
    return steps;
}
- (unsigned long long)historyBytes {
    uint64_t bytes = 0;
    rad3d_history_stats(_session, nullptr, &bytes);
    return bytes;
}
- (BOOL)undo:(NSError **)error { if (!rad3d_undo(_session)) return YES; if (error) *error = Rad3DError(); return NO; }
- (BOOL)redo:(NSError **)error { if (!rad3d_redo(_session)) return YES; if (error) *error = Rad3DError(); return NO; }
@end
