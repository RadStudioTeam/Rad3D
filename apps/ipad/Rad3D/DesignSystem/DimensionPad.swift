// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import SwiftUI

struct DimensionPad: View {
    nonisolated static func position(_ anchor:CGPoint, in size:CGSize, railInset:CGFloat = 108) -> CGPoint {
        SketchFloatingLayout.padCenter(anchor:anchor,in:size,padSize:SketchStyle.Pad.positionEnvelope,
                                       avoid:SketchFloatingLayout.defaultRailAvoid(in:size),
                                       insets:SketchLayoutInsets(top:28,left:railInset,bottom:28,right:railInset))
    }

    nonisolated static func positionedCenter(anchor:CGPoint, in size:CGSize,
        padSize:CGSize = CGSize(width:SketchStyle.Pad.width,height:SketchStyle.Pad.height),
        avoid:[CGRect] = [], insets:SketchLayoutInsets = .default) -> CGPoint {
        SketchFloatingLayout.padCenter(anchor:anchor,in:size,padSize:padSize,avoid:avoid,insets:insets)
    }

    let title: String
    let unit: String
    @Binding var text: String
    let error: String?
    let cancel: () -> Void
    let accept: () -> Void
    var canAccept: Bool = true
    var rule: SketchPadRule = .unrestricted

    @State private var model = SketchPadModel()
    @State private var lastInternalText: String?

    private var canSubmitNow: Bool { model.canSubmit(rule:rule) && canAccept }
    private var displayedError: String? { model.localError ?? error }

    private func writeBinding(_ value:String) {
        lastInternalText = value
        if text != value { text = value }
    }

    private func enter(_ key:String) {
        let value = model.press(key,rule:rule)
        if key == "OK" {
            guard value != nil, canAccept else { return }
            writeBinding(model.entry)
            accept()
            return
        }
        if model.expression.isEmpty {
            writeBinding(model.entry)
        } else if let value {
            writeBinding(SketchPadModel.formatResult(value))
        }
    }

    private func keyBackground(_ key:String) -> Color {
        if key == "OK" {
            return Color(uiColor:SketchStyle.Pad.okBackground).opacity(canSubmitNow ? 1 : SketchStyle.Pad.disabledOpacity)
        }
        return Color(uiColor:SketchStyle.Pad.keyBackground)
    }

    private func keyLabel(_ key:String) -> String {
        key == "OK" ? AppText.text("Confirm value") :
            (["⌫":AppText.text("Backspace"), "±":AppText.text("Toggle sign"), "C":AppText.text("Clear"), ".":AppText.text("Decimal point"), "÷":AppText.text("Divide by"), "×":AppText.text("Multiply by"), "−":AppText.text("Subtract"), "+":AppText.text("Add [2]")][key] ?? key)
    }

    var body: some View {
        let keys = ["7","8","9","÷","⌫","4","5","6","×","C","1","2","3","−","±","0",".","+","OK"]
        VStack(spacing:SketchStyle.Pad.contentSpacing) {
            HStack(spacing:SketchStyle.Pad.spacing) {
                Text(title).font(.caption.bold()).foregroundStyle(Color(uiColor:SketchStyle.Pad.titleForeground)).lineLimit(1)
                Spacer(minLength:SketchStyle.Pad.spacing)
                HStack(spacing:SketchStyle.Pad.spacing) {
                    Text(model.displayText.isEmpty ? " " : model.displayText).monospacedDigit().lineLimit(1).minimumScaleFactor(0.55)
                    Text(unit).font(.caption)
                }
                .foregroundStyle(Color(uiColor:SketchStyle.Pad.readoutForeground))
                .padding(.horizontal,SketchStyle.Pad.spacing)
                .padding(.vertical,SketchStyle.Pad.spacing)
                .background(Color(uiColor:SketchStyle.Pad.entryBackground),
                            in:RoundedRectangle(cornerRadius:SketchStyle.Pad.keyCornerRadius))
                .accessibilityElement(children:.combine)
                .accessibilityLabel(AppText.format("Current value, %@", title))
                .accessibilityValue("\(model.displayText) \(unit)")
                Button(action:cancel) {
                    Image(systemName:"xmark.circle.fill")
                        .frame(width:SketchStyle.Pad.keyHeight,height:SketchStyle.Pad.keyHeight)
                }
                .accessibilityLabel(AppText.text("Cancel numeric input"))
            }
            .frame(minHeight:SketchStyle.Pad.headerHeight)

            Group {
                if let message = displayedError {
                    Text(message).font(.caption).foregroundStyle(Color(uiColor:SketchStyle.Pad.error))
                        .lineLimit(1).minimumScaleFactor(0.72)
                        .accessibilityLabel(AppText.text("Numeric input hint")).accessibilityValue(message)
                }
            }
            .frame(maxWidth:.infinity,minHeight:SketchStyle.Pad.errorHeight,maxHeight:SketchStyle.Pad.errorHeight)

            Grid(horizontalSpacing:SketchStyle.Pad.spacing,verticalSpacing:SketchStyle.Pad.spacing) {
                ForEach(0..<4,id:\.self) { row in
                    GridRow {
                        ForEach(0..<(row == 3 ? 4 : 5),id:\.self) { col in
                            let key = keys[row*5+col]
                            Button { enter(key) } label: {
                                Text(key == "OK" ? "✓" : key)
                                    .foregroundStyle(Color(uiColor:key == "OK" ? SketchStyle.Pad.okForeground : SketchStyle.Pad.keyForeground))
                                    .frame(maxWidth:.infinity,minHeight:SketchStyle.Pad.keyHeight).contentShape(Rectangle())
                            }
                                .background(keyBackground(key),in:RoundedRectangle(cornerRadius:SketchStyle.Pad.keyCornerRadius))
                                .disabled(key == "OK" && !canSubmitNow)
                                .accessibilityLabel(keyLabel(key))
                                .accessibilityHint(key == "OK" && !canSubmitNow ? AppText.text("Current input is invalid") : "")
                                .gridCellColumns(key == "OK" ? 2 : 1)
                        }
                    }
                }
            }.font(.system(size:SketchStyle.Pad.fontSize,weight:.medium))
        }
        .buttonStyle(.plain)
        .padding(.horizontal,SketchStyle.Pad.horizontalPadding)
        .padding(.vertical,SketchStyle.Pad.verticalPadding)
        .frame(width:SketchStyle.Pad.width,height:SketchStyle.Pad.height)
        .background(Color(uiColor:SketchStyle.Pad.background),in:RoundedRectangle(cornerRadius:SketchStyle.Pad.cornerRadius))
        .overlay(RoundedRectangle(cornerRadius:SketchStyle.Pad.cornerRadius)
            .stroke(Color(uiColor:SketchStyle.Pad.borderColor),lineWidth:SketchStyle.Pad.strokeWidth))
        .shadow(radius:SketchStyle.Pad.cornerRadius)
        .onAppear { model.reset(forText:text) }
        .onChange(of:title) { _ in model.reset(forText:text) }
        .onChange(of:text) { _ in
            if let last = lastInternalText {
                lastInternalText = nil
                if text == last { return }
            }
            model.syncExternalText(text)
        }
    }
}
