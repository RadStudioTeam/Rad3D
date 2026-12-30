// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import MetalKit
import SwiftUI
import simd

enum ViewportPass {
    case display(edges: Bool, vertices: Bool)
    case identifiers(PickKind)
}

extension PlateView {
    func encode(_ encoder: MTLRenderCommandEncoder, size: CGSize, origin: CGPoint,
                        pass: ViewportPass, viewpoint: Camera? = nil) {
        let picking, edge, vertex: Bool
        switch pass {
        case .display(let edges, let vertices):
            (picking, edge, vertex) = (false, edges, vertices)
        case .identifiers(let kind):
            (picking, edge, vertex) = (true, kind == .edge, kind == .vertex)
        }
        let live = picking ? nil : previewBuffers
        guard let c = viewpoint ?? camera?.wrappedValue, let depth else { return }
        let fit = 0.83 * min(bounds.width, bounds.height) * c.scale
        let transform = SIMD4<Float>(Float(fit / size.width), Float(fit / size.height),
            Float(2 * (bounds.midX + c.offset.width - origin.x) / size.width),
            Float(-2 * (bounds.midY + c.offset.height - origin.y) / size.height))
        let options = SIMD4<Float>(Float(size.width), Float(size.height),
                                   picking ? (vertex ? 2 : (edge ? 1 : 0)) : 0,
                                   picking ? 1 : (live == nil ? 0 : -1))
        var uniforms = (centerRadius, transform, SIMD4(cos(c.yaw), sin(c.yaw), cos(c.tilt), sin(c.tilt)), options)
        var appearance: Int32 = SketchStyle.isLight ? 1 : 0
        if grid && !picking, let gridPipeline {
            var gridStep = Float(c.gridStepMM(radius: Double(centerRadius.w), viewport: bounds.size))
            encoder.setRenderPipelineState(gridPipeline)
            encoder.setFragmentBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
            encoder.setFragmentBytes(&gridStep, length: 4, index: 3)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        }
        guard let vertices = live?.1 ?? self.vertices, let faces = live?.2 ?? self.faces,
              let fill = picking ? pickFaces : pipeline else { return }
        func bindSelected(_ ids: [PickID]) {
            let selected = [PickID(UInt32(ids.count), 0)] + ids
            selected.withUnsafeBytes { raw in
                if raw.count <= 4096 {
                    encoder.setVertexBytes(raw.baseAddress!, length: raw.count, index: 3)
                } else {
                    encoder.setVertexBuffer(device?.makeBuffer(bytes: raw.baseAddress!, length: raw.count), offset: 0, index: 3)
                }
            }
        }
        let sel = selection?.wrappedValue
        var faceIDs: [PickID] = []
        var edgeIDs: [PickID] = []
        var vertexIDs: [PickID] = []
        if !picking && live == nil {
            if let dragging {
                faceIDs = [dragging.id]
            } else if pickSketchPlanes {
                if hoverID.y != 0 { faceIDs = [hoverID] }
            } else {
                if let sel {
                    switch sel.kind {
                    case .face, .body: faceIDs = sel.highlightIDs
                    case .edge: edgeIDs = sel.highlightIDs
                    case .vertex: vertexIDs = sel.highlightIDs
                    }
                }
                if hoverID.y != 0 {
                    switch hoverKind {
                    case .face: faceIDs.append(hoverID)
                    case .edge: edgeIDs.append(hoverID)
                    case .vertex: vertexIDs.append(hoverID)
                    case .body: break
                    }
                }
            }
        }
        encoder.setRenderPipelineState(fill)
        var style = SIMD2<Int32>(Int32(surfaceStyle.rawValue), 0)
        if !picking {
            encoder.setFragmentBytes(&style, length: 8, index: 0)
            encoder.setFragmentBytes(&appearance, length: 4, index: 2)
        }
        encoder.setDepthStencilState(depth)
        encoder.setVertexBuffer(vertices, offset: 0, index: 0)
        encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
        encoder.setVertexBuffer(faces, offset: 0, index: 2)
        encoder.setVertexBuffer(live?.3 ?? normals, offset: 0, index: 4)
        bindSelected(faceIDs)
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: vertices.length / 12)
        // Visual overlay passes never change the integer ID pick pass.
        guard live == nil, let stroke = picking ? pickEdges : edgePipeline else { return }
        encoder.setRenderPipelineState(stroke)
        func lines(_ positions: MTLBuffer?, _ ids: MTLBuffer?, hidden: Bool = false) {
            guard let positions, let ids else { return }
            encoder.setDepthStencilState(hidden ? occludedDepth : depth)
            if !picking {
                style.y = hidden ? 1 : (!visibleEdges && uniforms.3.z == 1 ? 2 : 0)
                encoder.setFragmentBytes(&style, length: 8, index: 0)
            }
            encoder.setVertexBuffer(positions, offset: 0, index: 0)
            encoder.setVertexBuffer(ids, offset: 0, index: 2)
            encoder.setVertexBytes(&appearance, length: 4, index: 5)
            encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: ids.length / 8 * 6)
        }
        if picking {
            if vertex { lines(points, pointIDs) }
            else if edge { lines(segments, edges) }
            return
        }
        let hasActiveEdges = !edgeIDs.isEmpty
        if visibleEdges || hiddenEdges || edge || hasActiveEdges {
            uniforms.3.z = (edge || hasActiveEdges) ? 1 : 0
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            bindSelected(edgeIDs)
            if hiddenEdges { lines(segments, edges, hidden: true) }
            if visibleEdges || edge || hasActiveEdges {
                lines(segments, edges)
            }
        }
        let hasActiveVertices = !vertexIDs.isEmpty
        if vertex || hasActiveVertices {
            uniforms.3.z = 2
            encoder.setVertexBytes(&uniforms, length: MemoryLayout.size(ofValue: uniforms), index: 1)
            bindSelected(vertexIDs)
            lines(points, pointIDs)
        }
    }

    static let shader = """
    #include <metal_stdlib>
    using namespace metal;
    struct GridOut { float4 position [[position]]; float2 clip; };
    vertex GridOut gridVertex(uint i [[vertex_id]]) {
        float2 p = float2(i==1 ? 3 : -1, i==2 ? 3 : -1);
        return {float4(p, 1, 1), p};
    }
    fragment float4 gridColor(GridOut in [[stage_in]], constant float4 *u [[buffer(1)]],
                             constant int &appearance [[buffer(2)]],
                             constant float &gridStep [[buffer(3)]]) {
        // Invert the orthographic camera on world Z=0, in millimetres.
        float4 r=u[2];
        float2 q=(in.clip-u[1].zw)*u[0].w/u[1].xy;
        bool light = appearance == 1;
        float3 base = light ? float3(.933,.941,.953) : float3(.075,.085,.10);
        float3 side = light ? float3(.62,.66,.70) : float3(.30,.36,.44);
        float3 grid = light ? float3(.72,.75,.78) : float3(.16,.20,.25);
        float3 axisX = light ? float3(.72,.24,.20) : float3(.86,.37,.32);
        float3 axisY = light ? float3(.14,.48,.32) : float3(.26,.65,.45);
        if (abs(r.z)<.015) {
            float axis=abs(q.y-u[0].z*r.w)/max(fwidth(q.y),.0001);
            return float4(mix(base,side,1-smoothstep(.5,1.5,axis)),1);
        }
        q.y=(q.y-u[0].z*r.w)/r.z;
        float2 xy=u[0].xy+float2(r.x*q.x+r.y*q.y,-r.y*q.x+r.x*q.y);
        float2 pixel=max(fwidth(xy),float2(.0001));
        float stepSize=max(gridStep,0.001);
        float2 d=abs(xy-stepSize*round(xy/stepSize))/pixel;
        float2 line=(1-smoothstep(.2,1.2,d))*(1-smoothstep(.12,.35,pixel/stepSize));
        float3 color=mix(base,grid,max(line.x,line.y));
        float2 axis=1-smoothstep(.8,2.,abs(xy)/pixel);
        color=mix(color,axisX,axis.y);
        color=mix(color,axisY,axis.x);
        return float4(color,1);
    }
    bool containsID(constant uint2 *selected, uint2 ref) {
        for (uint i=1; i<=selected[0].x; ++i) if (all(ref==selected[i])) return true;
        return false;
    }
    // Body selections pass (body, 0): match their faces without expanding
    // the selection into hundreds of thousands of face IDs on the CPU.
    bool containsFaceID(constant uint2 *selected, uint2 ref) {
        for (uint i=1; i<=selected[0].x; ++i) {
            uint2 s=selected[i];
            if (all(ref==s) || (s.y==0 && ref.x==s.x)) return true;
        }
        return false;
    }
    struct Out {
        float4 position [[position]];
        float3 color;
        uint2 ref [[flat]];
        float3 normal;
        float strokeDistance;
    };
    float3 rotatePoint(float3 p, float4 r) {
        float2 xy = float2(r.x*p.x-r.y*p.y, r.y*p.x+r.x*p.y);
        return float3(xy.x, r.z*xy.y-r.w*p.z, r.w*xy.y+r.z*p.z);
    }
    float4 project(float3 vertexPosition, constant float4 *u) {
        float3 p = rotatePoint((vertexPosition-u[0].xyz)/u[0].w, u[2]);
        return float4(p.xy*u[1].xy+u[1].zw, 0.5-(u[3].w<0 ? 0.025 : 0.48)*p.z, 1);
    }
    vertex Out projectMesh(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]],
                           device const packed_float3 *normals [[buffer(4)]]) {
        float3 n = normals[i];
        if (dot(n,n) < 0.0001) {
            // Imported triangle meshes have no analytic surface.
            uint base = (i/3)*3;
            float3 a = v[base], b = v[base+1], c = v[base+2];
            n = cross(b-a,c-a);
        }
        uint2 ref = u[3].z > 0 ? uint2(0) : ids[i/3];
        float highlight = (ref.y && containsFaceID(selected,ref)) ? 1.0 : 0.0;
        return {project(v[i],u), float3(highlight), ref, rotatePoint(n,u[2]),0};
    }
    vertex Out projectEdge(uint i [[vertex_id]], device const packed_float3 *v [[buffer(0)]],
                           constant float4 *u [[buffer(1)]], device const uint2 *ids [[buffer(2)]],
                           constant uint2 *selected [[buffer(3)]],
                           constant int *appearance [[buffer(5)]]) {
        uint s=i/6, k=i%6;
        bool active=u[3].z>0 && containsID(selected,ids[s]) && u[3].w==0;
        float3 idle = (appearance && appearance[0]==1) ? float3(.18,.22,.28) : float3(.06,.16,.26);
        if (u[3].z==2) {
            float4 point=project(v[s],u);
            float2 corner=float2(k==0 || k==1 || k==3 ? -1 : 1,k==0 || k==2 || k==5 ? -1 : 1);
            point.xy += corner*(active ? 14 : 9)/u[3].xy;
            point.z -= .00015;
            return {point,active ? float3(1,.47,.02) : idle,ids[s],float3(0),0};
        }
        float4 a=project(v[2*s],u), b=project(v[2*s+1],u);
        float2 delta=(b.xy-a.xy)*u[3].xy;
        float2 normal=float2(-delta.y,delta.x)/max(length(delta),0.00001);
        float4 p=(k==0 || k==1 || k==3) ? a : b;
        float signValue=(k==0 || k==2 || k==5) ? -1 : 1;
        p.xy += signValue*normal*(active ? 4.5 : 1.6)/u[3].xy;
        p.z -= 0.00015;
        return {p,active ? float3(1,.47,.02) : idle,ids[s],float3(0), (k==0 || k==1 || k==3) ? 0.0 : length(delta)*.5};
    }
    fragment float4 shade(Out in [[stage_in]], constant int2 &style [[buffer(0)]],
                          constant int &appearance [[buffer(2)]]) {
        if (style.y==1) {
            if (fract(in.strokeDistance/14.0) > .58) discard_fragment();
            return appearance==1 ? float4(.42,.45,.50,1) : float4(.42,.49,.58,1);
        }
        if (style.y==2 && in.color.x<.9) discard_fragment();
        if (dot(in.normal,in.normal) == 0) return float4(in.color,1);
        float light = saturate(dot(normalize(in.normal),normalize(float3(-0.4,0.7,0.65))));
        float3 color = mix(float3(0.09,0.23,0.38),float3(0.34,0.72,0.95),light);
        if (style.x==1) color = mix(float3(.22,.23,.25),float3(.87,.88,.90),light);
        if (style.x==2) color = .5+.5*normalize(in.normal);
        if (in.color.x > 0.5) color = mix(float3(.8,.27,.03),float3(1,.72,.18),light);
        return float4(color,1);
    }
    fragment uint2 identify(Out in [[stage_in]]) { return in.ref; }
    """
}
