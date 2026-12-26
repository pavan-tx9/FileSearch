import AppKit
import FileSearch

/// What a search field needs. An app has one, for as long as it runs.
@MainActor
final class SearchModel: ObservableObject {
    @Published var typed = "" {
        didSet { if typed != oldValue { searchAgain() } }
    }
    @Published private(set) var hits: [FileSearch.Hit] = []
    @Published private(set) var status: FileSearch.Status?

    private let search: FileSearch?
    private var task: Task<Void, Never>?

    init() {
        search = try? FileSearch()
        // New files, or the list is loaded: what is shown may not be right any more.
        search?.changed = { [weak self] in self?.searchAgain() }
    }

    /// The search field appears, and is gone again.
    func begin() { search?.begin() }
    func end() { search?.end() }

    private func searchAgain() {
        status = search?.status
        // The search for the letter before is of no use any more.
        task?.cancel()
        task = Task { [search, typed] in
            // `nil` if it was cancelled. What is shown stays until there is something newer, so nothing flickers.
            guard let found = await search?.results(typed) else { return }
            hits = found.hits
        }
    }

    func open(_ hit: FileSearch.Hit) {
        NSWorkspace.shared.open(hit.url)
        search?.opened(hit.url)
    }

    func reveal(_ hit: FileSearch.Hit) {
        NSWorkspace.shared.activateFileViewerSelecting([hit.url])
        search?.opened(hit.url)
    }
}
