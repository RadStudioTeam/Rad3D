// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#import <Foundation/Foundation.h>
#include "../../../core/include/rad3d/interaction.h"
#include "../../../core/include/rad3d/selection.h"
#include "../../../core/include/rad3d/motion.h"
#include "../../../core/include/rad3d/sketch_edit.h"
#include "../../../core/include/rad3d/recognition.h"
#include "../../../core/include/rad3d/slot.h"
#include "../../../core/include/rad3d/solid_interaction.h"
#include "../../../core/include/rad3d/c_api.h"

NS_ASSUME_NONNULL_BEGIN
typedef struct {
    uint32_t body, element;
    int32_t kind;
    double x,y,z,nx,ny,nz,size,diameter;
} Rad3DMetric;
@interface Rad3DCoreBridge : NSObject
- (instancetype)init;
- (BOOL)createMountingPlate:(NSError * _Nullable * _Nullable)error;
- (NSInteger)bodyCount;
@property(nonatomic, readonly) NSInteger stage;
@property(nonatomic, readonly) BOOL canRedo;
@property(nonatomic, readonly) BOOL canUndo;
@property(nonatomic, readonly) NSInteger historySteps;
@property(nonatomic, readonly) unsigned long long historyBytes;
- (nullable Rad3DCoreBridge *)edit:(rad3d_edit)edit revision:(uint64_t)revision
                            values:(NSArray<NSNumber *> *)values error:(NSError **)error;
- (nullable NSArray<NSArray<NSNumber *> *> *)itemsWithError:(NSError **)error;
@property(nonatomic, readonly) NSArray<NSNumber *> *plateValues;
- (BOOL)saveCheckpoint:(NSString *)path error:(NSError **)error;
- (BOOL)saveDiagnosticCopy:(NSString *)path error:(NSError **)error;
- (nullable Rad3DCoreBridge *)openCheckpoint:(NSString *)path error:(NSError **)error;
- (nullable Rad3DCoreBridge *)openProject:(NSString *)path error:(NSError **)error;
- (nullable Rad3DCoreBridge *)importSTEP:(NSString *)path revision:(uint64_t)revision
                                    error:(NSError **)error;
- (nullable Rad3DCoreBridge *)importSTL:(NSString *)path revision:(uint64_t)revision
                                   error:(NSError **)error;
@property(nonatomic, readonly) NSString *documentID;
- (nullable Rad3DCoreBridge *)saveIndependentProject:(NSString *)path error:(NSError **)error;
- (BOOL)saveProject:(NSString *)path create:(BOOL)create revision:(uint64_t)revision error:(NSError **)error;
- (BOOL)exportProject:(NSString *)path format:(int)format error:(NSError **)error;
- (nullable Rad3DCoreBridge *)candidate:(NSInteger)action revision:(uint64_t)revision
                                    a:(double)a b:(double)b c:(double)c error:(NSError **)error;
- (nullable NSData *)meshWithError:(NSError **)error;
- (nullable NSDictionary<NSString *, NSData *> *)sceneWithError:(NSError **)error;
- (nullable NSString *)sketchesJSONWithError:(NSError **)error;
- (nullable NSString *)referenceDiagnosisWithError:(NSError **)error;
- (nullable Rad3DCoreBridge *)rebindPreview:(NSString *)json revision:(uint64_t)revision error:(NSError **)error;
- (BOOL)applyRebind:(Rad3DCoreBridge *)preview error:(NSError **)error;
- (nullable NSString *)dependenciesJSONWithError:(NSError **)error;
- (nullable NSString *)affectedFeaturesJSONForKind:(NSInteger)kind id:(NSInteger)id
                                              error:(NSError **)error;
- (nullable Rad3DCoreBridge *)sketchCommand:(NSString *)json revision:(uint64_t)revision
                                        error:(NSError **)error;
- (nullable Rad3DCoreBridge *)formSketch:(NSInteger)sketch contour:(NSInteger)contour operation:(NSInteger)operation
                                    form:(NSInteger)form amount:(double)amount
                                 reverse:(BOOL)reverse body:(NSInteger)body
                                revision:(uint64_t)revision error:(NSError **)error;
- (nullable Rad3DCoreBridge *)loftFromSketch:(NSInteger)sketchA profile:(NSInteger)profileA
                                       sketch:(NSInteger)sketchB profile:(NSInteger)profileB
                                     revision:(uint64_t)revision error:(NSError **)error;
- (nullable Rad3DCoreBridge *)sweepFromSketch:(NSInteger)sketchA profile:(NSInteger)profileA
                                       sketch:(NSInteger)sketchB profile:(NSInteger)profileB
                                     revision:(uint64_t)revision error:(NSError **)error;
- (nullable NSNumber *)volumeWithError:(NSError **)error;
- (unsigned long long)revision;
- (BOOL)undo:(NSError * _Nullable * _Nullable)error;
- (BOOL)redo:(NSError * _Nullable * _Nullable)error;
@end
NS_ASSUME_NONNULL_END
