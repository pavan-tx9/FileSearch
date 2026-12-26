// A search in the terminal, to see that it works: swift run -c release try-search [folder]
import FileSearch
import Foundation

let root = CommandLine.arguments.dropFirst().first.map { URL(fileURLWithPath: $0) }
let store = FileManager.default.temporaryDirectory.appendingPathComponent("try-search-\(getpid())")
let search = try FileSearch(root: root, store: store)
search.begin()
// Someone who types can start before everything is read. Piped input would be too early.
let early: [FileSearch.State] = isatty(STDIN_FILENO) == 1 ? [.resting, .loading] : [.resting, .loading, .reading]
while early.contains(search.status.state) { usleep(1000) }
print("Type something, and nothing to end.")
while let typed = readLine(), !typed.isEmpty {
    let start = Date()
    guard let found = await search.results(typed, most: 10) else { continue }
    let took = Date().timeIntervalSince(start) * 1000
    for hit in found.hits { print("  \(hit.path)") }
    let status = search.status
    print(String(format: "%.2f ms, %d files and folders, %@", took, status.count, "\(status.state)"))
}
search.end()
try? FileManager.default.removeItem(at: store)
