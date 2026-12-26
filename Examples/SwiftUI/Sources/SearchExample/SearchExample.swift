import AppKit
import FileSearch
import SwiftUI

/// The smallest app there is around a search: `swift run` in this folder.
@main
struct SearchExample: App {
    @NSApplicationDelegateAdaptor private var delegate: Delegate

    var body: some Scene {
        WindowGroup("Search") { SearchView() }
    }

    /// Without a bundle, macOS doesn't take it for an app by itself.
    final class Delegate: NSObject, NSApplicationDelegate {
        func applicationDidFinishLaunching(_ notification: Notification) {
            NSApp.setActivationPolicy(.regular)
            NSApp.activate(ignoringOtherApps: true)
        }

        func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    }
}

struct SearchView: View {
    @StateObject private var model = SearchModel()
    @State private var selected: FileSearch.Hit.ID?
    @FocusState private var isTyping: Bool

    var body: some View {
        VStack(spacing: 0) {
            TextField("Search files and folders", text: $model.typed)
                .textFieldStyle(.plain)
                .font(.title2)
                .padding()
                .focused($isTyping)
                .onSubmit { model.hits.first.map(model.open) }
            Divider()
            List(model.hits, selection: $selected) { HitRow(hit: $0) }
                .contextMenu(forSelectionType: FileSearch.Hit.ID.self) { ids in
                    if let hit = hit(ids) { Button("Show in Finder") { model.reveal(hit) } }
                } primaryAction: { ids in
                    if let hit = hit(ids) { model.open(hit) }
                }
            Divider()
            Text(footer).font(.caption).foregroundStyle(.secondary).padding(6)
        }
        .frame(minWidth: 520, minHeight: 360)
        .onAppear {
            model.begin()
            isTyping = true
        }
        .onDisappear { model.end() }
    }

    private func hit(_ ids: Set<FileSearch.Hit.ID>) -> FileSearch.Hit? { model.hits.first { ids.contains($0.id) } }

    private var footer: String {
        guard let status = model.status else { return " " }
        let count = status.count.formatted()
        switch status.state {
        case .reading: return "\(count) files and folders so far…"
        case .failed: return "The disk can't be read."
        case .ready where !status.leftOut.isEmpty: return "\(count) files and folders. Some folders need permission."
        case .ready: return "\(count) files and folders"
        case .resting, .loading: return " "
        }
    }
}

struct HitRow: View {
    let hit: FileSearch.Hit

    var body: some View {
        HStack {
            Image(nsImage: NSWorkspace.shared.icon(forFile: hit.path))
            VStack(alignment: .leading) {
                Text(hit.name)
                Text(path).font(.caption).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle)
            }
        }
    }

    /// The whole path, with what was meant in bold.
    private var path: AttributedString {
        var text = AttributedString()
        var at = hit.path.startIndex
        for mark in hit.highlights {
            text += AttributedString(hit.path[at..<mark.lowerBound])
            var meant = AttributedString(hit.path[mark])
            meant.inlinePresentationIntent = .stronglyEmphasized
            text += meant
            at = mark.upperBound
        }
        return text + AttributedString(hit.path[at...])
    }
}
