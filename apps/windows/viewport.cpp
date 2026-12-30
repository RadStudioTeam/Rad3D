// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "viewport.hpp"
#include "occt_display.hpp"
#include "ui_text.hpp"
#include <AIS_Triangulation.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_GridParams.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GProp_GProps.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_LineAspect.hxx>
#include <WNT_Window.hxx>
#include <V3d_DirectionalLight.hxx>
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <Prs3d_ShadingAspect.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <Prs3d_PointAspect.hxx>
#include <NCollection_IndexedMap.hxx>

namespace {
Quantity_Color rgb(int r, int g, int b) {
    return Quantity_Color(r / 255., g / 255., b / 255., Quantity_TOC_sRGB);
}
Quantity_Color bodyColor(const std::string& hex) {
    auto nibble=[](char c)->int {
        if (c>='0' && c<='9') return c-'0';
        if (c>='A' && c<='F') return c-'A'+10;
        if (c>='a' && c<='f') return c-'a'+10;
        return -1;
    };
    if (hex.size()==7 && hex[0]=='#') {
        int r=nibble(hex[1])*16+nibble(hex[2]);
        int g=nibble(hex[3])*16+nibble(hex[4]);
        int b=nibble(hex[5])*16+nibble(hex[6]);
        if (r>=0 && g>=0 && b>=0) return rgb(r,g,b);
    }
    return rgb(74,144,217);
}
TopoDS_Shape profileGroup(const rad3d::Plane& plane,const std::vector<rad3d::Profile>& profiles) {
    gp_Ax2 a(gp_Pnt(plane.origin.x,plane.origin.y,plane.origin.z),
             gp_Dir(plane.normal.x,plane.normal.y,plane.normal.z),
             gp_Dir(plane.right.x,plane.right.y,plane.right.z));
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    bool any=false;
    for (const auto& profile:profiles) {
        if (profile.radius==0 && !profile.ellipse && profile.chain.empty()) {
            auto p=a.Location().Translated(gp_Vec(a.XDirection())*profile.start.u+
                                          gp_Vec(a.YDirection())*profile.start.v);
            builder.Add(group,BRepBuilderAPI_MakeVertex(p).Shape());
            any=true;
        } else {
            builder.Add(group,rad3d::OcctDisplay::outline(plane,profile));
            any=true;
        }
    }
    return any ? TopoDS_Shape(group) : TopoDS_Shape{};
}
}

Viewport::Viewport(HWND canvas) {
    occ::handle<OpenGl_GraphicDriver> driver =
        new OpenGl_GraphicDriver(new Aspect_DisplayConnection());
    occ::handle<V3d_Viewer> viewer = new V3d_Viewer(driver);
    viewer->SetDefaultLights();
    viewer->SetLightOn();
    viewer->SetLightOn(new V3d_DirectionalLight(gp_Dir(0.4,0.3,-1.0)));
    context = new AIS_InteractiveContext(viewer);
    view = viewer->CreateView();
    view->SetWindow(new WNT_Window(canvas));
    view->SetBackgroundColor(rgb(239, 243, 248));
    view->TriedronDisplay(Aspect_TOTP_LEFT_LOWER, rgb(40, 57, 77), 0.09, V3d_ZBUFFER);
    context->SetPixelTolerance(5);
    mode(false);
    grid(true);
    view->SetProj(V3d_XposYnegZpos);
}

void Viewport::sync(const rad3d::Document& doc, int active, bool refit,int excludeSketch) {
    if (!manip.IsNull()) {
        stopDrag();
        manip->Detach();
        manip.Nullify();
    }
    clear();
    context->RemoveAll(false);
    measurement.Nullify();
    outline.Nullify();
    highlighted.Nullify();
    vertexMark.Nullify();
    parts.clear();
    sketches.clear();
    bodyColors.clear();
    for (const auto& s:doc.sketches()) {
        if (!s.visible || s.profiles.empty() || s.id==excludeSketch) continue;
        auto& wire=sketches[s.id];
        wire=new AIS_Shape(profileGroup(s.plane,s.profiles));
        wire->SetZLayer(Graphic3d_ZLayerId_Topmost);
        wire->SetWidth(2);
        wire->SetColor(rgb(0,130,98));
        context->Display(wire,AIS_WireFrame,-1,false);
    }
    hasMesh=false;
    for (const auto& body : doc.bodies()) {
        if (!body.visible) continue;
        if (body.solid.isMesh()) {
            occ::handle<AIS_Triangulation> mesh=new AIS_Triangulation(rad3d::OcctDisplay::mesh(body.solid));
            auto color=bodyColor(body.color);
            bodyColors[body.id]=color;
            mesh->SetColor(color);
            context->Display(mesh,0,-1,false);
            hasMesh=true;
            continue;
        }
        auto& part = parts[body.id];
        part = new AIS_Shape(rad3d::OcctDisplay::shape(body.solid));
        auto color=bodyColor(body.color);
        bodyColors[body.id]=color;
        part->SetColor(color);
        part->SetMaterial(Graphic3d_NameOfMaterial_Satin);
        part->SetOwnDeviationCoefficient(0.00015);
        part->Attributes()->SetFaceBoundaryDraw(true);
        part->Attributes()->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(rgb(37,62,85),Aspect_TOL_SOLID,1.2));
        context->Display(part,AIS_Shaded,AIS_Shape::SelectionMode(edges ? TopAbs_EDGE : TopAbs_FACE),false);
    }
    focus(active);
    if (refit) fit();
}

void Viewport::markSketch(int id) {
    for (auto& [key,wire]:sketches)
        context->SetColor(wire,key==id?rgb(255,123,20):rgb(0,130,98),false);
    view->Redraw();
}

void Viewport::focus(int id) {
    markSketch(0);
    const auto gray=rgb(174,185,199);
    for (auto& [key,part] : parts) {
        auto found=bodyColors.find(key);
        auto base=found!=bodyColors.end()?found->second:rgb(74,144,217);
        if (key==id) {
            context->SetColor(part,base,false);
        } else {
            // Keep the object's hue visible while muting non-active parts.
            Quantity_Color muted(base.Red()*0.55+gray.Red()*0.45,
                                 base.Green()*0.55+gray.Green()*0.45,
                                 base.Blue()*0.55+gray.Blue()*0.45,Quantity_TOC_sRGB);
            context->SetColor(part,muted,false);
        }
    }
    view->Redraw();
}

void Viewport::grid(bool enabled) {
    if (enabled) {
        Aspect_GridParams params;
        params.SetScale(0.1);
        params.SetColor(rgb(207, 217, 228));
        params.SetZOffset(0.05);
        params.SetIsDrawAxis(false);
        view->GridDisplay(params,sketchAxes);
    } else {
        view->GridErase();
    }
    gridOn = enabled;
    view->Redraw();
}

void Viewport::alignSketch(const rad3d::Plane& p) {
    sketchPlane=p;
    auto o=p.origin,n=p.normal,x=p.right;
    sketchAxes=gp_Ax3({o.x,o.y,o.z},{n.x,n.y,n.z},{x.x,x.y,x.z});
    auto camera=view->Camera();
    camera->SetDirection(sketchAxes.Direction().Reversed());
    camera->SetUp(sketchAxes.YDirection());
    if (parts.empty() && !hasMesh && sketches.empty()) {
        camera->SetEyeAndCenter(gp_Pnt(o.x,o.y,o.z).Translated(gp_Vec(sketchAxes.Direction())*500),
                                gp_Pnt(o.x,o.y,o.z));
        view->SetSize(180);
    } else fit();
    grid(gridOn);
}

rad3d::UV Viewport::projectSketch(int x,int y) {
    double a,b,c,i,j,k;
    view->ConvertWithProj(x,y,a,b,c,i,j,k);
    gp_Vec offset(sketchAxes.Location(),gp_Pnt(a,b,c)),ray(i,j,k),normal(sketchAxes.Direction());
    if (std::abs(ray.Dot(normal))<1e-9) throw std::runtime_error("Parallel view");
    offset-=ray*(offset.Dot(normal)/ray.Dot(normal));
    return {offset.Dot(gp_Vec(sketchAxes.XDirection())),offset.Dot(gp_Vec(sketchAxes.YDirection()))};
}

void Viewport::drawProfile(const rad3d::Profile& p) {
    drawProfiles({p});
}

void Viewport::drawProfiles(const std::vector<rad3d::Profile>& profiles) {
    if (!outline.IsNull()) context->Remove(outline,false);
    outline.Nullify();
    if (profiles.empty()) { view->Redraw(); return; }
    auto shape=profileGroup(sketchPlane,profiles);
    if (shape.IsNull()) { view->Redraw(); return; }
    outline=new AIS_Shape(shape);
    outline->SetZLayer(Graphic3d_ZLayerId_Topmost);
    bool closed=std::ranges::all_of(profiles,[](const auto& p){return p.closed();});
    outline->SetColor(closed?rgb(0,130,98):rgb(22,100,225));
    outline->SetWidth(3);
    context->Display(outline,AIS_WireFrame,-1,false);
    view->Redraw();
}

void Viewport::markElement(const rad3d::Profile* profile,int index,rad3d::UV q) {
    for (auto h:{highlighted,vertexMark}) if (!h.IsNull()) context->Remove(h,false);
    highlighted.Nullify();
    vertexMark.Nullify();
    if (profile) {
        rad3d::Profile one;
        if (profile->radius) one=*profile;
        else {
            one.start=profile->from(index);
            one.chain.push_back(profile->chain.at(index));
            one.chain.back().restart.reset();
        }
        highlighted=new AIS_Shape(rad3d::OcctDisplay::outline(sketchPlane,one));
        highlighted->SetWidth(5);
        highlighted->SetColor(rgb(255,123,20));
        auto p=sketchAxes.Location().Translated(gp_Vec(sketchAxes.XDirection())*q.u+
            gp_Vec(sketchAxes.YDirection())*q.v);
        vertexMark=new AIS_Shape(BRepBuilderAPI_MakeVertex(p).Shape());
        vertexMark->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_POINT,rgb(26,74,198),10));
        for (auto h:{highlighted,vertexMark}) {
            h->SetZLayer(Graphic3d_ZLayerId_Topmost);
            context->Display(h,AIS_WireFrame,-1,false);
            context->SetDisplayPriority(h,Graphic3d_DisplayPriority_Highlight);
        }
    }
    view->Redraw();
}

bool Viewport::nearestVertex(int x,int y,rad3d::Point& world,int& bodyId,int& vertexIndex) {
    double best=196.0; // 14 px pick radius
    bool found=false;
    for (const auto& [id,part]:parts) {
        if (part.IsNull()) continue;
        NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
        TopExp::MapShapes(part->Shape(),TopAbs_VERTEX,map);
        for (int i=1;i<=map.Extent();++i) {
            auto p=BRep_Tool::Pnt(TopoDS::Vertex(map(i)));
            int u=0,t=0;
            view->Convert(p.X(),p.Y(),p.Z(),u,t);
            double d=double(u-x)*double(u-x)+double(t-y)*double(t-y);
            if (d<best) {
                best=d; found=true;
                world={p.X(),p.Y(),p.Z()};
                bodyId=id; vertexIndex=i;
            }
        }
    }
    return found;
}

void Viewport::clearMeasureOverlay() {
    if (!measurement.IsNull()) context->Remove(measurement,false);
    measurement.Nullify();
    view->Redraw();
}

void Viewport::measureOverlay(const std::vector<rad3d::Point>& points,bool connect) {
    if (!measurement.IsNull()) context->Remove(measurement,false);
    measurement.Nullify();
    if (points.empty()) { view->Redraw(); return; }
    BRep_Builder builder;
    TopoDS_Compound group;
    builder.MakeCompound(group);
    for (const auto& p:points) {
        if (!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) continue;
        builder.Add(group,BRepBuilderAPI_MakeVertex(gp_Pnt(p.x,p.y,p.z)).Shape());
    }
    if (connect && points.size()>=2) {
        auto a=points[0],b=points[1];
        if (std::hypot(a.x-b.x,std::hypot(a.y-b.y,a.z-b.z))>1e-7) {
            BRepBuilderAPI_MakeEdge makeEdge(gp_Pnt(a.x,a.y,a.z),gp_Pnt(b.x,b.y,b.z));
            TopoDS_Edge edge=makeEdge.Edge();
            builder.Add(group,edge);
        }
    }
    measurement=new AIS_Shape(group);
    measurement->SetZLayer(Graphic3d_ZLayerId_Topmost);
    measurement->SetColor(rgb(255,123,20));
    measurement->SetWidth(3);
    measurement->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_PLUS,rgb(255,123,20),4));
    context->Display(measurement,AIS_WireFrame,-1,false);
    context->SetDisplayPriority(measurement,Graphic3d_DisplayPriority_Highlight);
    view->Redraw();
}

void Viewport::fit() {
    if (parts.empty() && !hasMesh && sketches.empty() && outline.IsNull()) return;
    view->FitAll(0.23, false);
    view->ZFitAll();
    view->Redraw();
}

void Viewport::home(bool top) {
    sketchAxes=gp_Ax3(gp::XOY());
    grid(gridOn);
    view->SetProj(top ? V3d_Zpos : V3d_XposYnegZpos);
    fit();
}

void Viewport::clear() {
    context->ClearDetected(false);
    context->ClearSelected(false);
    selected = TopAbs_SHAPE;
    pickedId = 0;
    element = 0;
    selection.clear();
    measure = 0;
    view->Redraw();
}

void Viewport::mode(bool edge) {
    clear();
    edges = edge;
    for (auto& [id,part] : parts) {
        context->Deactivate(part);
        context->Activate(part, AIS_Shape::SelectionMode(edge ? TopAbs_EDGE : TopAbs_FACE));
    }
    for (auto kind : {Prs3d_TypeOfHighlight_LocalDynamic, Prs3d_TypeOfHighlight_LocalSelected}) {
        auto style = context->HighlightStyle(kind);
        const bool hover = kind == Prs3d_TypeOfHighlight_LocalDynamic;
        style->SetDisplayMode(edge ? AIS_WireFrame : AIS_Shaded);
        style->SetColor(edge ? rgb(255, 123, 20) : rgb(22, 123, 255));
        style->SetTransparency(hover && !edge ? 0.55f : 0.f);
        occ::handle<Prs3d_ShadingAspect> fill = new Prs3d_ShadingAspect();
        fill->SetColor(hover ? rgb(95,177,255) : rgb(22,113,226));
        fill->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        style->SetShadingAspect(fill);
        style->SetBasicFillAreaAspect(edge ? nullptr : fill->Aspect());
        style->LineAspect()->SetWidth(hover ? 2.0 : 4.0);
    }
}

void Viewport::hover(int x, int y) { context->MoveTo(x, y, view, true); }
void Viewport::leave() { context->ClearDetected(true); }

void Viewport::pick(int x, int y) {
    context->MoveTo(x, y, view, false);
    context->SelectDetected();
    context->InitSelected();
    if (!context->MoreSelected() || !context->HasSelectedShape()) {
        clear();
        return;
    }
    const auto shape = context->SelectedShape();
    for (const auto& [id,part] : parts)
        if (context->SelectedInteractive() == part) pickedId = id;
    selected = shape.ShapeType();
    NCollection_IndexedMap<TopoDS_Shape,TopTools_ShapeMapHasher> map;
    TopExp::MapShapes(parts.at(pickedId)->Shape(),selected,map);
    element=map.FindIndex(shape);
    GProp_GProps props;
    if (selected == TopAbs_FACE) BRepGProp::SurfaceProperties(shape, props);
    else BRepGProp::LinearProperties(shape, props);
    measure = props.Mass();
    if (selected==TopAbs_EDGE) {
        BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        double span=curve.LastParameter()-curve.FirstParameter();
        bool fullCircle=curve.IsClosed() || std::abs(span-2*std::numbers::pi)<1e-4;
        if (curve.GetType()==GeomAbs_Circle && fullCircle) {
            measure=2*curve.Circle().Radius();
            selection=ui::fmt(L"圆直径   {:.3f} mm", measure);
        } else selection=ui::fmt(L"边长   {:.3f} mm", measure);
    } else selection=ui::fmt(L"面积   {:.3f} mm²", measure);
    context->ClearDetected(false);
    view->Redraw();
}

void Viewport::gizmo(int id,rad3d::Point pivot,int rotationAxis) {
    const bool rotate=rotationAxis>=0;
    manip=new AIS_Manipulator(gp_Ax2(gp_Pnt(pivot.x,pivot.y,pivot.z),gp::DZ(),gp::DX()));
    manip->SetModeActivationOnDetection(true);
    manip->SetZoomPersistence(true);
    manip->SetSize(105);
    manip->SetPart(AIS_MM_Scaling,false);
    manip->SetPart(AIS_MM_TranslationPlane,false);
    manip->SetPart(AIS_MM_Translation,!rotate);
    for (int i=0;i<3;++i) manip->SetPart(i,AIS_MM_Rotation,i==rotationAxis);
    AIS_Manipulator::OptionsForAttach options;
    options.SetAdjustPosition(false).SetEnableModes(false);
    manip->Attach(parts.at(id),options);
    manip->EnableMode(rotate ? AIS_MM_Rotation : AIS_MM_Translation);
    view->Redraw();
}

int Viewport::handleAxis(int x,int y) {
    if (manip.IsNull()) return -1;
    context->MoveTo(x,y,view,true);
    return context->HasDetected() && context->DetectedInteractive()==manip && manip->HasActiveMode() ?
        manip->ActiveAxisIndex() : -1;
}

bool Viewport::startDrag(int x,int y) {
    if (handleAxis(x,y)<0) return false;
    manip->StartTransform(x,y,view);
    dragging=manip->HasActiveTransformation();
    return dragging;
}

gp_Trsf Viewport::dragTo(int x,int y) {
    auto tr=manip->Transform(x,y,view);
    view->Redraw();
    return tr;
}

void Viewport::stopDrag() {
    if (dragging) manip->StopTransform(false);
    dragging=false;
}

void Viewport::zoom(int x, int y, int delta) {
    if (!delta) return;
    const auto scale = view->Scale();
    if ((delta > 0 && scale > 1e5) || (delta < 0 && scale < 1e-3)) return;
    view->StartZoomAtPoint(x, y);
    view->ZoomAtPoint(x, y, x + std::clamp(delta / 3, -160, 160), y);
    view->Redraw();
}
