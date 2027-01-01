import CFinder
import Foundation
import XCTest

@testable import FileSearch

/// What Swift adds. What is found, and in which order, is tested in C: `Tests/CFinderTests/run.sh`.
final class FileSearchTests: XCTestCase {
    private let files = FileManager.default
    private var base = URL(fileURLWithPath: "/")
    private var root: URL { base.appendingPathComponent("root") }

    override func setUpWithError() throws {
        base = files.temporaryDirectory.appendingPathComponent("FileSearchTests-\(UUID().uuidString)")
        try files.createDirectory(at: root.appendingPathComponent("Invoices"), withIntermediateDirectories: true)
        // As the library has it. `resolvingSymlinksInPath` would leave out "/private" on a Mac.
        let real = try XCTUnwrap(realpath(base.path, nil))
        defer { free(real) }
        base = URL(fileURLWithPath: String(cString: real))
        for n in 0..<300 { try Data([1]).write(to: root.appendingPathComponent("Invoices/invoice \(n).pdf")) }
        try Data("café".utf8).write(to: root.appendingPathComponent("Übersicht für Café.txt"))
    }

    override func tearDownWithError() throws { try files.removeItem(at: base) }

    private func made(skip: [URL] = []) throws -> FileSearch {
        try FileSearch(root: root, store: base.appendingPathComponent("list"), skip: skip)
    }

    private func wait(_ most: TimeInterval = 15, until isSo: () async throws -> Bool) async throws {
        let end = Date() + most
        while try await !isSo() {
            guard Date() < end else { return XCTFail("It took more than \(most) seconds.") }
            try await Task.sleep(nanoseconds: 10_000_000)
        }
    }

    private func ready(_ search: FileSearch) async throws {
        search.begin()
        try await wait { search.status.state == .ready }
    }

    func testWhatAHitSays() async throws {
        let search = try made()
        try await ready(search)
        XCTAssertGreaterThanOrEqual(search.status.count, 302)
        XCTAssertEqual(search.status.leftOut, [])

        let first = await search.results("invoi")?.hits.first
        let folder = try XCTUnwrap(first)
        XCTAssertEqual(folder.name, "Invoices")
        XCTAssertEqual(folder.kind, .folder)
        XCTAssertEqual(folder.url.path, root.path + "/Invoices")
        XCTAssertEqual(folder.highlights.map { String(folder.path[$0]) }, ["Invoi"])

        let accents = search.search("ubersicht cafe").hits
        XCTAssertEqual(accents.map(\.name), ["Übersicht für Café.txt"])
        XCTAssertEqual(accents[0].highlights.map { accents[0].path[$0].precomposedStringWithCanonicalMapping }, ["Übersicht", "Café"])
        XCTAssertEqual(accents[0].size, 5)
        XCTAssertEqual(accents[0].modified.timeIntervalSinceNow, 0, accuracy: 600)

        let some = search.search("invoice pdf", most: 7)
        XCTAssertEqual(some.hits.count, 7)
        XCTAssertTrue(some.more)
        XCTAssertTrue(search.search("").hits.isEmpty)
        XCTAssertFalse(search.search("inovice 27").hits.isEmpty)
        search.end()
    }

    func testFilters() async throws {
        let search = try made()
        try await ready(search)
        XCTAssertEqual(search.search("invoice", filter: .init(kind: .folder)).hits.map(\.name), ["Invoices"])
        XCTAssertEqual(search.search("cafe", filter: .init(below: root.appendingPathComponent("Invoices"))).hits.count, 0)
        XCTAssertEqual(search.search("txt | pdf", filter: .init(minimumSize: 2)).hits.count, 1)
        XCTAssertEqual(search.search("txt | pdf", filter: .init(maximumSize: 1)).hits.count, 200)
        XCTAssertEqual(search.search("cafe", filter: .init(maximumSize: 4)).hits.count, 0)
        XCTAssertEqual(search.search("cafe", filter: .init(maximumSize: 5)).hits.count, 1)
        XCTAssertEqual(search.search("cafe", filter: .init(maximumSize: .max)).hits.count, 1)
        XCTAssertEqual(search.search("cafe", filter: .init(maximumSize: 0)).hits.count, 0)
        XCTAssertEqual(search.search("cafe", filter: .init(changedSince: Date() - 600)).hits.count, 1)
        XCTAssertEqual(search.search("cafe", filter: .init(changedSince: Date() + 600)).hits.count, 0)
        XCTAssertEqual(search.search("pdf", filter: .init(unchangedSince: Date(timeIntervalSince1970: 1000))).hits.count, 0)
    }

    func testWhatChanges() async throws {
        let search = try made()
        try await ready(search)
        let told = expectation(description: "changed is called, on the main thread")
        told.assertForOverFulfill = false
        search.changed = {
            XCTAssertTrue(Thread.isMainThread)
            told.fulfill()
        }
        let new = root.appendingPathComponent("Invoices/something new.txt")
        try Data(count: 10).write(to: new)
        search.touched(root.appendingPathComponent("Invoices"))
        try await wait { search.search("something new").hits.first?.size == 10 }
        await fulfillment(of: [told], timeout: 5)
        try files.removeItem(at: new)
        // Nobody tells of this one.
        try await wait { search.search("something new").hits.isEmpty }
    }

    func testFolderSizes() async throws {
        let search = try made()
        let early = await search.total(of: root)
        XCTAssertNil(early)
        try await ready(search)
        let invoices = root.appendingPathComponent("Invoices")
        try files.linkItem(at: invoices.appendingPathComponent("invoice 1.pdf"), to: root.appendingPathComponent("the same"))
        try Data(count: 50).write(to: invoices.appendingPathComponent("large.bin"))
        search.touched(root)
        search.touched(invoices)
        try await wait { await search.total(of: self.root) == FileSearch.Total(finder_total(size: 355, room: 355, files: 302, incomplete: 0)) }
        let inner = await search.total(of: invoices)
        XCTAssertEqual(inner?.size, 350)
        XCTAssertEqual(inner?.files, 301)
        XCTAssertEqual(inner?.isComplete, true)
        let nothing = await search.total(of: root.appendingPathComponent("not there"))
        XCTAssertNil(nothing)

        let shown = await search.contents(of: root)
        XCTAssertEqual(shown?.hits.map(\.name), ["Invoices", "Übersicht für Café.txt", "the same"])
        XCTAssertEqual(shown?.hits.map(\.size), [350, 5, 1])
        XCTAssertEqual(shown?.hits.first?.total, inner)
        XCTAssertNil(search.search("invoices").hits.first?.total)
    }

    func testLists() async throws {
        let search = try made()
        try await ready(search)
        let old = root.appendingPathComponent("Invoices/invoice 7.pdf")
        try files.setAttributes([.modificationDate: Date() + 1000], ofItemAtPath: old.path)
        search.touched(old.deletingLastPathComponent())
        try await wait { await search.list(.newest, filter: .init(kind: .file), most: 1)?.hits.first?.name == "invoice 7.pdf" }
        let biggest = await search.list(.biggest, filter: .init(kind: .file), most: 2)
        XCTAssertEqual(biggest?.hits.map(\.name), ["Übersicht für Café.txt", "invoice 0.pdf"])
        XCTAssertEqual(biggest?.more, true)
        let folders = await search.list(.biggest, filter: .init(kind: .folder))
        XCTAssertEqual(folders?.hits.map(\.name), ["Invoices"])
        XCTAssertEqual(folders?.hits.first?.size, 300)
        let small = await search.list(.biggest, filter: .init(kind: .file, maximumSize: 1), most: 1000)
        XCTAssertEqual(small?.hits.count, 300)
        let task = Task { () -> FileSearch.Results? in
            withUnsafeCurrentTask { $0?.cancel() }
            return await search.list(.biggest)
        }
        let none = await task.value
        XCTAssertNil(none)
    }

    func testDuplicates() async throws {
        let copies = root.appendingPathComponent("Copies")
        try files.createDirectory(at: copies, withIntermediateDirectories: true)
        for name in ["a", "b", "c"] { try Data(repeating: 7, count: 20_000).write(to: copies.appendingPathComponent(name)) }
        try Data(repeating: 8, count: 20_000).write(to: copies.appendingPathComponent("d"))
        let search = try made()
        let early = await search.duplicates()
        XCTAssertNil(early)
        try await ready(search)
        let whole = expectation(description: "progress comes to its end")
        whole.assertForOverFulfill = false
        let found = await search.duplicates(filter: .init(minimumSize: 2)) { if $0 == 1 { whole.fulfill() } }
        await fulfillment(of: [whole], timeout: 5)
        XCTAssertEqual(found?.groups.map(\.size), [20_000])
        XCTAssertEqual(found?.groups.first?.urls.map(\.lastPathComponent), ["a", "b", "c"])
        XCTAssertEqual(found?.groups.map(\.room), [40_000])
        XCTAssertEqual(found?.skipped, 0)
        let ones = await search.duplicates(filter: .init(below: root.appendingPathComponent("Invoices")))
        XCTAssertEqual(ones?.groups.first?.paths.count, 300)
        let task = Task { () -> FileSearch.Duplicates? in
            withUnsafeCurrentTask { $0?.cancel() }
            return await search.duplicates()
        }
        let none = await task.value
        XCTAssertNil(none)
    }

    func testWhatWasOpenedComesFirst() async throws {
        let search = try made()
        try await ready(search)
        let one = root.appendingPathComponent("Invoices/invoice 237.pdf")
        XCTAssertNotEqual(search.search("invoice pdf").hits.first?.url.path, one.path)
        for _ in 0..<3 { search.opened(one) }
        try await wait { search.search("invoice pdf").hits.first?.url.path == one.path }
    }

    func testSkippedFolders() async throws {
        let search = try made(skip: [root.appendingPathComponent("Invoices")])
        try await ready(search)
        XCTAssertTrue(search.search("invoice").hits.isEmpty)
        XCTAssertFalse(search.search("cafe").hits.isEmpty)
    }

    func testAFolderThatIsNotThereYet() async throws {
        let later = base.appendingPathComponent("later")
        let search = try FileSearch(root: later, store: base.appendingPathComponent("list"))
        search.begin()
        try await wait { search.status.state == .failed }
        try files.createDirectory(at: later.appendingPathComponent("here now"), withIntermediateDirectories: true)
        try await wait { search.search("here now").hits.count == 1 }
    }

    func testCancelledSearches() async throws {
        let search = try made()
        try await ready(search)
        let task = Task { () -> FileSearch.Results? in
            withUnsafeCurrentTask { $0?.cancel() }
            return await search.results("invoice")
        }
        let found = await task.value
        XCTAssertNil(found)
        let many = await withTaskGroup(of: Bool.self) { all in
            for n in 0..<200 { all.addTask { await search.results("invoice \(n)")?.hits.isEmpty == false } }
            return await all.reduce(true) { $0 && $1 }
        }
        XCTAssertTrue(many)
    }

    func testItCanGoAtAnyTime() throws {
        for n in 0..<20 {
            let search = try FileSearch(root: root, store: base.appendingPathComponent("list \(n % 3)-\(n)"))
            search.changed = {}
            search.begin()
            usleep(UInt32(n) * 500)
        }
        // They are freed on another thread, and the folder has to stay until then.
        usleep(500_000)
    }
}
