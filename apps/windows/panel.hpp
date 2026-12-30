// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include "viewport.hpp"
#include <rad3d/execution.hpp>
#include <rad3d/advanced.hpp>
#include <rad3d/features.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/recovery.hpp>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <memory>
#include <rad3d/files.hpp>

class Panel {
public:
    static constexpr int width = 292;
    void init(HWND frame, Viewport& viewport);
    void command(int id, int code);
    void choose(int id);
    void verify(std::ostream& log);
    void verifyFiles(std::ostream& log);
    void verifyTools(HWND canvas,std::ostream& log);
    void beginTool();
    void toolCommand(int id,int code);
    void preview();
    void finishTool(bool apply);
    void toolClick(HWND canvas,int x,int y);
    void toolDrag(int x,int y);
    void toolbarMouseUp();
    bool editing=false;
    bool drawing=false;
    void beginSketch(int sketchId=0);
    void sketchCommand(int id,int code);
    void sketchMouse(int x,int y,bool click);
    void sketchMouseUp(int x,int y);
    void endSketch(bool apply);
    void verifySketch(HWND,std::ostream&);
    void verifySketchObjects(std::ostream&);
    void verifySketchList(std::ostream&);
    void verifyS3(HWND,std::ostream&);
    void verifyS4(HWND,std::ostream&);
    bool sketchPreview() const { return drawing && candidate.has_value(); }
    void fileMenu();
    bool shortcut(WPARAM key);
    bool confirm();
    const wchar_t* state() const;
    bool projectMode=false;
    bool measuring=false;
    bool featureMode=false;
    bool appearanceMode=false;
    bool advancedMode=false;
    void beginMeasure();
    void endMeasure();
    void measureCommand(int id,int code);
    void measureClick(int x,int y);
    void verifyS5(HWND,std::ostream&);
    void verifyR17(HWND,std::ostream&);
    void verifyR18(HWND,std::ostream&);
    void verifyR19(HWND,std::ostream&);
    void verifyR20(HWND,std::ostream&);
    void verifyI18n(HWND,std::ostream&);
    void verifyThumbnail(HWND,std::ostream&);
    void setNote(const wchar_t* text);
    void beginProjects();
    void endProjects();
    void projectCommand(int id,int code);
    void beginFeatures();
    void endFeatures();
    void featureCommand(int id,int code);
    void featureClick(int x,int y);
    void beginAppearance();
    void endAppearance();
    void appearanceCommand(int id,int code);
    void beginAdvanced();
    void endAdvanced();
    void advancedCommand(int id,int code);
    void autosaveTick();
    void pollPreview();
    void settlePreviewForTest();
    bool previewBusy() const;
    int previewTestDelayMs=0;
    ~Panel();
private:
    enum class SaveState { Clean, Dirty, AutoSaving, AutoSaved, AutoFailed, Saving, SaveFailed };
    int selectedSketch=0, editingSketch=0;
    bool elementMode=false;
    bool draggingVertex=false;
    int dragContour=-1, dragEdge=-1;
    void chooseSketch(int id);
    void setElementMode(bool enabled);
    void updateElements(int pos=0);
    void updateConstraints(int pos=0);
    void updateContours();
    void updateRegions();
    void updateSketchControls(bool enabled);
    void configureAction(bool applyDefaults);
    void addConstraint(int kind);
    void addAdvancedConstraint(rad3d::ConstraintKind kind);
    std::wstring constraintPickHint() const;
    void eraseCurrentElement();
    std::vector<int> chosenRegions() const;
    bool hasGeometry() const;
    rad3d::Profile* activeProfile();
    const rad3d::Profile* activeProfile() const;
    void showElement();
    void changeElement(int action);
    rad3d::Sketch draft() const;
    rad3d::files::Path legacy;
    rad3d::Plane plane;
    std::optional<rad3d::Plane> support;
    std::optional<rad3d::Sketch> working;
    int currentContour=-1;
    std::optional<rad3d::UV> through;
    std::optional<rad3d::PointRef> coincidentFirst;
    std::optional<rad3d::Constraint> constraintPick;
    void initSketch();
    void addSketchPoint(rad3d::UV);
    void resetSketch();
    std::optional<rad3d::Document> candidate;
    int resultId=0;
    bool updating=false,waiting=false;
    rad3d::ToolParams params;
    std::vector<HWND> normalControls;
    enum class PreviewKind { None, Tool, Sketch };
    std::unique_ptr<rad3d::PreviewJob> previewJob;
    PreviewKind previewKind=PreviewKind::None;
    std::uint64_t previewSequence=0;
    std::uint64_t previewRevision=0;
    void cancelPreview();
    void previewDelay(std::stop_token) const;
    void submitToolPreview();
    void submitSketchPreview();
    void finishToolPreview(rad3d::PreviewOutcome&&);
    void finishSketchPreview(rad3d::PreviewOutcome&&);
    bool previewPending() const;
    void initTools();
    void resetTool();
    void toolMessage(const wchar_t*);
    HWND parent{};
    HFONT font{};
    Viewport* vp{};
    rad3d::Document doc;
    rad3d::files::Path path;
    bool dirty=false;
    std::uint64_t baseRevision=0;
    std::uint64_t autoRevision=0;
    std::string autosaveId;
    std::uint64_t autosaveDue=0;
    bool autosaveArmed=false;
    SaveState saveState=SaveState::Clean;
    std::wstring lastSaveError;
    void updateTitle();
    void scheduleAutosave();
    void performAutosave();
    rad3d::projects::Library library;
    rad3d::recovery::Store recovery;
    std::vector<rad3d::projects::Project> projectItems;
    std::vector<rad3d::projects::TrashEntry> trashItems;
    std::vector<rad3d::recovery::Record> recoveryItems;
    void initProjects();
    void refreshProjects();
    void updateProjectButtons();
    void updateProjectThumbnail();
    void releaseProjectThumbnail();
    void captureThumbnail(const rad3d::files::Path& projectPath);
    void projectMessage(const wchar_t*);
    // R20 project page thumbnail: 0 = selected active project, 1 = trash entry,
    // 2 = recovery candidate. Only active projects can own a thumbnail sidecar.
    int thumbnailFocus=0;
    HBITMAP thumbnailBitmap=nullptr;
    bool openProjectPath(const rad3d::files::Path& source);
    void adoptRecovered(rad3d::Document document);
    bool isolated=false;
    int isolateKind=0, isolateId=0;
    std::vector<int> isolateBodies, isolateSketches;
    void isolateCurrent();
    void restoreIsolation();
    void resetIsolation();
    struct MeasureFace {
        int bodyId=0;
        int face=0;
        rad3d::Point origin{};
        rad3d::Point normal{};
    };
    std::vector<rad3d::Point> measurePoints;
    std::vector<MeasureFace> measureFaces;
    int measureKind=0;
    int measurePrecision=3;
    double measureValue=0;
    bool measureHasValue=false;
    bool measureSavedEdges=false;
    void initMeasure();
    void resetMeasure();
    void updateMeasureDisplay();
    void initFeatures();
    void refreshFeaturePage();
    int featureSelectedId=0;
    int featureReselectBodyId=0;
    std::vector<int> featureReselectEdges;
    std::optional<rad3d::SketchFeatureRequest> pendingSketchFeature;
    bool sketchFeatureReady=false;
    void initAppearance();
    void refreshAppearancePage();
    void initAdvanced();
    void refreshAdvancedPage();
    std::wstring advancedName() const;
    std::wstring advancedIssueText(const rad3d::AdvancedOutcome&) const;
    int advancedKind=0;
    std::optional<rad3d::Document> advancedCandidate;
    std::optional<rad3d::Solid> advancedSolid;
    int advancedResultId=0;
    void status(bool modified);
    bool fileAction(int command);
    void store(const rad3d::files::Path&);
    void load(rad3d::Document,rad3d::files::Path);
    void replaceScene(rad3d::Document,int id);
    void clearNote();
    void importModel(const rad3d::files::Path&,double scale);
    int active = 0;
    HWND item(int id) const { return GetDlgItem(parent,id); }
    void refresh(bool fit);
    void fields();
    void addBody();
    void operands(int previous);
};
