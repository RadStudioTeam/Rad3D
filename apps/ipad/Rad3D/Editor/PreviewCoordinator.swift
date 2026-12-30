// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
import Foundation

#if !UI_PREVIEW
/// A ticket outlives the worker until its displayed result is accepted or rejected.
@MainActor
final class PreviewCoordinator {
    enum Channel { case model, pair, drag, sketch }
    struct Ticket {
        let id = UUID()
        let channel: Channel
        let source: DocumentSession
    }
    var model: Task<Void, Never>?
    var pair: Task<Void, Never>?
    var drag: Task<Void, Never>?
    private(set) var generation: UInt64 = 0
    private var active: [Channel: Ticket] = [:]

    func begin(_ channel: Channel, in source: DocumentSession) -> Ticket {
        cancel(channel)
        let ticket = Ticket(channel: channel, source: source)
        active[channel] = ticket
        return ticket
    }

    func accepts(_ ticket: Ticket) -> Bool { active[ticket.channel]?.id == ticket.id }

    func cancel(_ channel: Channel, accepting: Bool = false) {
        switch channel {
        case .sketch: break // SwiftUI cancels the task on input change or dismissal.
        case .model:
            model?.cancel()
            model = nil
            generation &+= 1
        case .pair:
            pair?.cancel()
            pair = nil
        case .drag:
            drag?.cancel()
            drag = nil
        }
        if let previous = active.removeValue(forKey: channel), !accepting {
            Task { await previous.source.discard(ticket: previous.id) }
        }
    }

    func cancelAll() {
        cancel(.model)
        cancel(.pair)
        cancel(.drag)
        cancel(.sketch)
    }
}
#endif
