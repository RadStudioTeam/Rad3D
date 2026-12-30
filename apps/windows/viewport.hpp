// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <windows.h>
#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_Manipulator.hxx>
#include <V3d_View.hxx>
#include <string>
#include <rad3d/document.hpp>
#include <rad3d/sketch.hpp>
#include <map>
#include <vector>

class Viewport {
public:
    explicit Viewport(HWND canvas);
    void sync(const rad3d::Document& doc, int active, bool refit,int excludeSketch=0);
    void markSketch(int id);
    void focus(int id);
    int pickedId = 0;
    int element = 0;
    void gizmo(int id,rad3d::Point pivot,int rotationAxis);
    bool startDrag(int x,int y);
    gp_Trsf dragTo(int x,int y);
    void stopDrag();
    bool dragging=false;
    int handleAxis(int x,int y);
    void grid(bool enabled);
    void alignSketch(const rad3d::Plane&);
    rad3d::UV projectSketch(int x,int y);
    void drawProfile(const rad3d::Profile&);
    void drawProfiles(const std::vector<rad3d::Profile>&);
    void markElement(const rad3d::Profile*,int,rad3d::UV);
    bool nearestVertex(int x,int y,rad3d::Point& world,int& bodyId,int& vertexIndex);
    void measureOverlay(const std::vector<rad3d::Point>& points,bool connect);
    void clearMeasureOverlay();
    void mode(bool edge);
    void clear();
    void home(bool top = false);
    void fit();
    void pick(int x, int y);
    void hover(int x, int y);
    void leave();
    void zoom(int x, int y, int delta);
    const std::wstring& status() const { return selection; }
    occ::handle<V3d_View> view;
    bool edges = false;
    bool gridOn = false;
    TopAbs_ShapeEnum selected = TopAbs_SHAPE;
    double measure = 0;
private:
    gp_Ax3 sketchAxes=gp_Ax3(gp::XOY());
    rad3d::Plane sketchPlane;
    occ::handle<AIS_Shape> outline;
    occ::handle<AIS_Shape> highlighted,vertexMark;
    occ::handle<AIS_Shape> measurement;
    occ::handle<AIS_Manipulator> manip;
    occ::handle<AIS_InteractiveContext> context;
    std::map<int,occ::handle<AIS_Shape>> parts;
    std::map<int,Quantity_Color> bodyColors;
    bool hasMesh = false;
    std::map<int,occ::handle<AIS_Shape>> sketches;
    std::wstring selection;
};
