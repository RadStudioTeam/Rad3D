// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import java.io.File;

/** M2 bridge and document smoke test, invoked by an adb debug intent. */
final class SelfTest {
    private static final double[] INITIAL = {0, 0, 20, 0, 20, 20, 25, 12, 32, 14};
    private static final double[] COMMITTED = {0, 0, 25, 12, 20, 20, 25, 12, 32, 14};

    private SelfTest() {}

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void checkPoints(double[] actual, double[] expected, String where) {
        check(actual != null && actual.length == expected.length,
                where + ": point count " + (actual == null ? "null" : actual.length));
        for (int i = 0; i < expected.length; i++)
            check(Math.abs(actual[i] - expected[i]) <= 1e-6,
                    where + ": coordinate " + i + " = " + actual[i] + ", want " + expected[i]);
    }

    private static int status(double[] frame) {
        check(frame != null && frame.length >= NativeEngine.HEADER, "missing drag frame");
        return (int) Math.round(frame[0]);
    }

    static String run(File dir) {
        StringBuilder report = new StringBuilder();
        NativeEngine engine = null;
        NativeEngine reopened = null;
        NativeEngine cancelEngine = null;
        NativeEngine staleEngine = null;
        try {
            long loadStart = System.nanoTime();
            engine = NativeEngine.create();
            long createUs = (System.nanoTime() - loadStart) / 1000;
            report.append("PASS m2 load=1 create_us=").append(createUs).append('\n');
            check(NativeEngine.selectionProbe(), "shared selection probe failed");
            report.append("PASS m3 selection=1 measure=1\n");
            int m3Bits = NativeEngine.m3Probe();
            check(m3Bits == 15, "shared M3 probe bits=" + m3Bits);
            report.append("PASS m3 motion=1 edit=1 recognition=1 slot=1\n");
            check(NativeEngine.m4Probe() == 1, "shared M4 3D probe failed");
            report.append("PASS m4 solid3d=1\n");
            check(NativeEngine.readScopeProbe(dir.getAbsolutePath()), "M2 read-scope probe failed");
            report.append("PASS m2 readScope=1 arbitraryName=1 otherSketch=1 selectById=1 arcReadOnly=1 preserveMixed=1 readOnlyRef=1 readOnlyConstrained=1\n");
            File broken = new File(dir, "p25-guard.rad3d");
            if (broken.isFile()) {
                byte[] before = java.nio.file.Files.readAllBytes(broken.toPath());
                File denied = new File(dir, "p25-denied-" + System.nanoTime() + ".rad3d");
                try (NativeEngine diagnostic = NativeEngine.open(broken.getAbsolutePath())) {
                    long initial = diagnostic.revision();
                    check(diagnostic.isReadOnly() && diagnostic.readOnlyReason().contains("重新选择特征 #2"),
                            "missing broken feature diagnostic");
                    check(diagnostic.sketchId() == 2 && diagnostic.selectSketch(3) &&
                            diagnostic.sketchId() == 3 && diagnostic.readOnlyReason().contains("重新选择特征 #2"),
                            "lost diagnostic protection on independent sketch switch");
                    check(diagnostic.isReadOnly() && !diagnostic.undo() &&
                            !diagnostic.beginDrag(200, 300, 1000, 1, 100, 300, 5, 0) &&
                            !diagnostic.save(denied.getAbsolutePath()) && !denied.exists() &&
                            diagnostic.revision() == initial, "diagnostic edit was not blocked");
                }
                check(java.util.Arrays.equals(before, java.nio.file.Files.readAllBytes(broken.toPath())),
                        "broken source was modified");
                report.append("PASS p25 readOnly=1 broken=2 editBlocked=1 saveBlocked=1 sourceUnchanged=1 switch=1\n");
            }
            check(engine.bodyCount() == 1, "expected one independent body");
            check(engine.revision() > 0, "new document has no revision");
            checkPoints(engine.points(), INITIAL, "initial sketch");
            int[] edges = engine.edgeEndpoints();
            check(edges.length == 6 && edges[0] == 0 && edges[1] == 1 &&
                    edges[2] == 1 && edges[3] == 2 && edges[4] == 3 && edges[5] == 4,
                    "initial edge topology");
            report.append("PASS m2 core=1 body=1 points=").append(engine.points().length / 2)
                    .append('\n');
            String dependency = engine.dependencyJson();
            check(dependency != null && dependency.contains("\"hasFeatureHistory\"") &&
                    dependency.contains("\"nodes\"") && dependency.contains("\"edges\""),
                    "dependency graph snapshot missing");
            report.append("PASS m2 dependencyGraph=1\n");
            check("[1]".equals(engine.affectedFeaturesJson(2, 1)),
                    "affected-feature query mismatch for feature #1");
            report.append("PASS m2 affectedFeatures=1\n");

            long revision = engine.revision();
            check(engine.beginDrag(200, 300, 1000, 1, 100, 300, 5, 0),
                    "selected endpoint was not captured");
            long previewStart = System.nanoTime();
            double[] preview = engine.feedDrag(revision, NativeEngine.PHASE_MOVE, 1,
                    11000, 228, 241);
            long previewUs = (System.nanoTime() - previewStart) / 1000;
            check(status(preview) == NativeEngine.STATUS_PREVIEW, "move did not preview");
            check(Math.round(preview[2]) == 1, "move did not snap");
            check(Math.abs(preview[5] - 25) <= 1e-6 && Math.abs(preview[6] - 12) <= 1e-6,
                    "snap target is not (25,12)");
            check(preview.length == NativeEngine.HEADER + INITIAL.length, "preview points missing");
            check(Math.abs(preview[NativeEngine.HEADER + 2] - 25) <= 1e-6 &&
                            Math.abs(preview[NativeEngine.HEADER + 3] - 12) <= 1e-6,
                    "preview did not move the shared endpoint");
            checkPoints(engine.points(), INITIAL, "preview must not write the document");
            report.append("PASS m2 preview=1 snapped=1 intent=")
                    .append(Math.round(preview[1])).append(" preview_us=").append(previewUs)
                    .append('\n');

            long commitStart = System.nanoTime();
            double[] committed = engine.feedDrag(revision, NativeEngine.PHASE_UP, 1,
                    12000, 201, 298);
            long commitUs = (System.nanoTime() - commitStart) / 1000;
            check(status(committed) == NativeEngine.STATUS_COMMIT, "up did not commit");
            check(committed.length == NativeEngine.HEADER + COMMITTED.length,
                    "commit frame points missing");
            check(engine.revision() > revision, "commit did not advance revision");
            checkPoints(engine.points(), COMMITTED, "committed sketch");
            check(engine.sketchJson().contains("\"name\":\"M2 Android\""), "sketch snapshot missing");
            report.append("PASS m2 commit=1 revision=").append(engine.revision())
                    .append(" commit_us=").append(commitUs).append('\n');

            long committedRevision = engine.revision();
            File file = new File(dir, "m2-save.rad3d");
            if (file.exists()) check(file.delete(), "cannot remove old test project");
            long saveStart = System.nanoTime();
            check(engine.save(file.getAbsolutePath()),
                    "save failed: " + engine.lastError());
            long saveUs = (System.nanoTime() - saveStart) / 1000;
            check(file.length() > 0, "saved project is empty");
            long openStart = System.nanoTime();
            reopened = NativeEngine.open(file.getAbsolutePath());
            long openUs = (System.nanoTime() - openStart) / 1000;
            check(reopened.bodyCount() == 1, "reopened project lost the body");
            check(reopened.revision() == committedRevision, "reopened revision differs");
            checkPoints(reopened.points(), COMMITTED, "reopened sketch");
            report.append("PASS m2 reopen=1 save_us=").append(saveUs)
                    .append(" open_us=").append(openUs).append('\n');
            reopened.close();
            reopened = null;

            check(engine.undo(), "single undo failed");
            checkPoints(engine.points(), INITIAL, "undo geometry");
            check(!engine.undo(), "undo went past the drag history");
            report.append("PASS m2 undo=1 revision=").append(engine.revision()).append('\n');

            cancelEngine = NativeEngine.create();
            long cancelRevision = cancelEngine.revision();
            check(cancelEngine.beginDrag(200, 300, 2000, 1, 100, 300, 5, 0),
                    "cancel drag was not captured");
            double[] cancelPreview = cancelEngine.feedDrag(cancelRevision,
                    NativeEngine.PHASE_MOVE, 1, 21000, 228, 241);
            check(status(cancelPreview) == NativeEngine.STATUS_PREVIEW, "cancel preview missing");
            cancelEngine.cancelDrag();
            check(cancelEngine.revision() == cancelRevision, "cancel changed revision");
            checkPoints(cancelEngine.points(), INITIAL, "cancel geometry");
            report.append("PASS m2 cancel=1 unchanged_revision=").append(cancelRevision).append('\n');

            staleEngine = NativeEngine.create();
            long staleRevision = staleEngine.revision();
            check(staleEngine.beginDrag(200, 300, 3000, 1, 100, 300, 5, 0),
                    "stale-revision drag was not captured");
            double[] stale = staleEngine.feedDrag(staleRevision - 1,
                    NativeEngine.PHASE_MOVE, 1, 31000, 228, 241);
            check(status(stale) == NativeEngine.STATUS_ABORT, "stale revision was accepted");
            check(staleEngine.revision() == staleRevision, "stale revision changed document");
            checkPoints(staleEngine.points(), INITIAL, "stale revision geometry");
            report.append("PASS m2 stale=abort revision=").append(staleRevision).append('\n');
            return report.toString();
        } catch (Throwable failure) {
            report.append("FAIL m2 ").append(failure).append('\n');
            StackTraceElement[] trace = failure.getStackTrace();
            for (int i = 0; i < Math.min(trace.length, 4); i++)
                report.append("  at ").append(trace[i]).append('\n');
            return report.toString();
        } finally {
            if (reopened != null) reopened.close();
            if (cancelEngine != null) cancelEngine.close();
            if (staleEngine != null) staleEngine.close();
            if (engine != null) engine.close();
        }
    }
}
