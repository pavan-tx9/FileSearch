import CFinder
import Foundation

/// Finds files by name and path, as they are typed.
///
///     let search = try FileSearch()
///     search.changed = { model.searchAgain() }
///     search.begin()                                  // the search field opens
///     let found = await search.results("report pdf")  // nil if the task was cancelled, as there is a newer one
///     search.end()                                    // the search field closes
///
/// Keep one for as long as the app runs. While nobody searches it uses no processor time and next to no memory.
/// `finder.h` says more about each of these.
public final class FileSearch: @unchecked Sendable {
    /// Folders macOS asks its user about before an app may read them.
    public struct HomeFolders: OptionSet, Sendable {
        public let rawValue: UInt32
        public init(rawValue: UInt32) { self.rawValue = rawValue }
        public static let desktop = HomeFolders(rawValue: 1)
        public static let documents = HomeFolders(rawValue: 2)
        public static let downloads = HomeFolders(rawValue: 4)
    }

    public enum Kind: Int32, Sendable {
        case folder = 1, file, link
        /// Such as a pipe or a device.
        case other
    }

    public enum State: Int32, Sendable {
        /// Nobody searches, and nothing is in memory.
        case resting
        /// The saved list is being loaded, which takes a moment.
        case loading
        /// Everything is read, which is only needed the first time and now and then. What was found so far can be searched.
        case reading
        case ready
        /// `root` isn't there, or can't be read. While someone searches, it is looked for again.
        case failed
    }

    public struct Status: Sendable {
        public let state: State
        /// How many files and folders there are, so far.
        public let count: Int
        /// Folders that couldn't be read.
        public let unread: Int
        /// These weren't read, so that macOS doesn't ask. See `allow`.
        public let leftOut: HomeFolders
    }

    public struct Filter: Sendable {
        /// Only what is somewhere below this folder.
        public var below: URL?
        public var kind: Kind?
        public var minimumSize: Int = 0
        /// In bytes. With it, only files are found, no folders.
        public var maximumSize: Int?
        public var changedSince: Date?
        public var unchangedSince: Date?
        /// Only what is right in `below`, and nothing further down.
        public var directly = false
        /// Also what programs keep for themselves: what is inside of an app, in a Library, in the folders of the system, or
        /// among dependencies and caches. It comes after everything else. Without it, a search still finds it if there is
        /// nothing else, and in such a folder.
        public var hasPrograms = true
        /// Only what is about as likely to be meant as the likeliest, for a list that is short because it knows.
        public var isLikely = false
        /// Also what is hidden, or in something hidden, further down than `below`.
        public var hasHidden = true
        public init(
            below: URL? = nil, kind: Kind? = nil, minimumSize: Int = 0, maximumSize: Int? = nil, changedSince: Date? = nil,
            unchangedSince: Date? = nil, directly: Bool = false, hasPrograms: Bool = true, isLikely: Bool = false,
            hasHidden: Bool = true
        ) {
            (self.below, self.kind, self.minimumSize, self.maximumSize) = (below, kind, minimumSize, maximumSize)
            (self.changedSince, self.unchangedSince, self.directly) = (changedSince, unchangedSince, directly)
            (self.hasPrograms, self.isLikely, self.hasHidden) = (hasPrograms, isLikely, hasHidden)
        }
    }

    /// How much is in a folder, with all that is further down in it.
    public struct Total: Hashable, Sendable {
        /// The length of all files, in bytes. One with several names (hard links) counts once.
        public let size: Int
        /// The same without what of it isn't on the disk, such as empty stretches in the image of a disk, or what is only in the cloud. Of the files in a list
        /// with several names, only one has it, so that the room of all files adds up to what they take.
        public let room: Int
        public let files: Int
        /// If not, there is more, or may be: something in there may not be read, is on another disk, or wasn't read yet.
        public let isComplete: Bool
        init(_ total: finder_total) {
            (size, room, files, isComplete) = (Int(clamping: total.size), Int(clamping: total.room), Int(clamping: total.files), total.incomplete == 0)
        }
    }

    public enum Order: Int32, Sendable {
        case biggest = 1, newest
    }

    public struct Hit: Identifiable, Hashable, Sendable {
        public var id: String { path }
        public let path: String
        public let kind: Kind
        /// 0 for folders, but in a list all that is in them.
        public let size: Int
        public let modified: Date
        /// Where in `path` the name starts, and what to highlight in it, in bytes of its UTF-8.
        public let nameStart: Int
        public let marks: [Range<Int>]
        /// Only in a list.
        public let total: Total?

        public var name: String { String(decoding: path.utf8.dropFirst(nameStart), as: UTF8.self) }
        public var url: URL { URL(fileURLWithPath: path, isDirectory: kind == .folder) }

        /// The same as `marks`, to be used with `path`.
        public var highlights: [Range<String.Index>] {
            let at = { self.path.utf8.index(self.path.utf8.startIndex, offsetBy: $0, limitedBy: self.path.utf8.endIndex) }
            return marks.compactMap { mark in
                guard let start = at(mark.lowerBound), let end = at(mark.upperBound) else { return nil }
                return start..<end
            }
        }
    }

    public struct Results: Sendable {
        /// Best first.
        public let hits: [Hit]
        /// There were others, or may be: a search for very much ends before it has looked everywhere.
        public let more: Bool
        /// Nothing has all of the words that were typed, so these are what has all but one.
        public let isPartial: Bool
    }

    /// Files that are the same to the last byte. Nothing is ever deleted.
    public struct Duplicates: Sendable {
        public struct Group: Hashable, Sendable {
            /// Of each file, in bytes.
            public let size: Int
            public let paths: [String]
            /// At least this goes free, in bytes, when all but one of them are deleted. Clones on a Mac share their room, and
            /// that isn't counted. On Linux nothing is known of clones.
            public let room: Int
            public var urls: [URL] { paths.map { URL(fileURLWithPath: $0, isDirectory: false) } }
        }
        /// Those that would free the most room come first.
        public let groups: [Group]
        /// Files that changed while they were read, may not be read, or are only in the cloud.
        public let skipped: Int
    }

    /// Whom to tell how far it is.
    private final class Progress: Sendable {
        let tell: @Sendable (Double) -> Void
        init(_ tell: @escaping @Sendable (Double) -> Void) { self.tell = tell }
    }

    /// What the library calls. It outlives neither the finder nor this.
    private final class Listener: @unchecked Sendable {
        private let lock = NSLock()
        private var call: (@MainActor () -> Void)?
        var changed: (@MainActor () -> Void)? {
            get { lock.withLock { call } }
            set { lock.withLock { call = newValue } }
        }
    }

    /// Tells a search that is going on to end. The C side reads it while it searches.
    private final class Stop: @unchecked Sendable {
        let flag = UnsafeMutablePointer<Int32>.allocate(capacity: 1)
        init() { flag.initialize(to: 0) }
        deinit { flag.deallocate() }
        func stop() { finder_stop(flag) }
    }

    private let finder: OpaquePointer
    private let listener: Listener
    private let queue = DispatchQueue(label: "FileSearch", qos: .userInteractive, attributes: .concurrent)
    /// For what reads many files, and mustn't slow down what someone waits for.
    private let slowQueue = DispatchQueue(label: "FileSearch.duplicates", qos: .utility, attributes: .concurrent)

    /// Called on the main thread when there is something new, or `status` has another state: search again. Don't have it
    /// keep this search alive: `[weak model]`.
    public var changed: (@MainActor () -> Void)? {
        get { listener.changed }
        set { listener.changed = newValue }
    }

    /// - Parameters:
    ///   - root: Search only what is in this folder. `nil` is the whole computer, without other disks and shares.
    ///   - store: Where the list is saved. `nil` is in the app's caches, in a folder for this `root`. Two at the same time
    ///     with the same `root` and other folders to skip each need their own.
    ///   - skip: Folders to leave out.
    ///   - allowed: Those the user already let the app into. Not needed with Full Disk Access.
    ///   - hold: How long the list stays in memory after the last search.
    public init(
        root: URL? = nil, store: URL? = nil, skip: [URL] = [], allowed: HomeFolders = [], hold: TimeInterval = 60
    ) throws {
        let store = try store ?? FileManager.default
            .url(for: .cachesDirectory, in: .userDomainMask, appropriateFor: nil, create: true)
            .appendingPathComponent(Bundle.main.bundleIdentifier ?? "FileSearch")
            .appendingPathComponent("FileSearch" + (root.map { "-" + Self.number(of: $0.path) } ?? ""))
        let listener = Listener()
        var copies: [UnsafeMutablePointer<CChar>?] = []
        func copy(_ url: URL?) -> UnsafePointer<CChar>? {
            let text = url.flatMap { strdup($0.path) }
            copies.append(text)
            return UnsafePointer(text)
        }
        defer { copies.forEach { free($0) } }
        let skipped = skip.map(copy)
        var options = finder_options()
        options.store = copy(store)
        options.root = copy(root)
        options.allowed = allowed.rawValue
        options.hold_seconds = UInt32(min(max(hold, 1), 86400))
        options.context = Unmanaged.passUnretained(listener).toOpaque()
        options.changed = { context in
            let listener = Unmanaged<Listener>.fromOpaque(context!).takeUnretainedValue()
            guard listener.changed != nil else { return }
            Task { @MainActor in listener.changed?() }
        }
        let made = skipped.withUnsafeBufferPointer { all in
            options.skip = all.baseAddress
            options.skip_count = all.count
            return finder_new(&options)
        }
        guard let made else { throw CocoaError(.featureUnsupported) }
        (self.finder, self.listener) = (made, listener)
    }

    deinit {
        // This may have to wait for the disk.
        let last = Last(finder: finder, listener: listener)
        listener.changed = nil
        DispatchQueue.global().async { withExtendedLifetime(last.listener) { finder_free(last.finder) } }
    }

    /// What is left when nobody uses it any more, and only one thread has.
    private struct Last: @unchecked Sendable {
        let finder: OpaquePointer
        let listener: Listener
    }

    /// The same each time the app runs, unlike `hashValue`.
    private static func number(of text: String) -> String {
        String(text.utf8.reduce(0xcbf2_9ce4_8422_2325 as UInt64) { ($0 ^ UInt64($1)) &* 0x100_0000_01b3 }, radix: 16)
    }

    /// The search field opens. Until `end` is called as often, the list is kept up to date.
    public func begin() { finder_begin(finder) }
    /// The search field closes. The list stays in memory for as long as `hold` says.
    public func end() { finder_end(finder) }

    /// The user let the app into these.
    public func allow(_ folders: HomeFolders) { finder_allow(finder, folders.rawValue) }

    /// The user opened this. What is used is put first.
    public func opened(_ url: URL) { finder_opened(finder, url.path) }

    /// Whether what is in this folder is something that programs keep for themselves, see `Filter`. The path alone says so.
    public static func isPrograms(_ folder: String) -> Bool { finder_is_programs(folder) }

    /// Forgets what was opened so far. The disk has forgotten it, too, when this returns, so it may take a moment. False if that didn't work.
    @discardableResult public func forgetOpened() -> Bool { finder_forget_opened(finder) }

    /// The app itself just changed something in this folder. A search has it at once, instead of a few seconds later.
    public func touched(_ folder: URL) { finder_touched(finder, folder.path) }

    /// How far it is, and how much there is to search.
    public var status: Status {
        var now = finder_status()
        finder_get_status(finder, &now)
        return Status(
            state: State(rawValue: now.state) ?? .failed, count: Int(now.count), unread: Int(now.unread),
            leftOut: HomeFolders(rawValue: now.left_out))
    }

    /// The best ones for what was typed. Searches on another thread, so the app never stands still. When the task is
    /// cancelled, the search ends at once, and this is `nil`.
    ///
    /// Words can be in any order, incomplete or have typos. `'word` is taken as it is, `^word` is at the start, `word$` at
    /// the end, `!word` isn't in there, `a | b` is either, and `~/` is the home folder.
    ///
    /// - Parameters:
    ///   - typed: What is in the search field, as it is. With nothing in it, nothing is found.
    ///   - filter: What to leave out, whatever is typed.
    ///   - most: No more than this many.
    public func results(_ typed: String, filter: Filter = Filter(), most: Int = 200) async -> Results? {
        await elsewhere { self.search(typed, filter: filter, most: most, stop: $0) }
    }

    /// Does this on another thread, and tells it to stop when the task is cancelled.
    private func elsewhere<T: Sendable>(slowly: Bool = false, _ what: @escaping @Sendable (Stop) -> T) async -> T? {
        let stop = Stop()
        let found: T = await withTaskCancellationHandler {
            await withCheckedContinuation { done in (slowly ? slowQueue : queue).async { done.resume(returning: what(stop)) } }
        } onCancel: {
            stop.stop()
        }
        return Task.isCancelled ? nil : found
    }

    /// How much is in this folder. `nil` if the task was cancelled or it isn't known: there is no such folder, or the list
    /// isn't loaded yet. `changed` is called when it is, and whenever it may be another one: ask again.
    public func total(of folder: URL) async -> Total? {
        await elsewhere { _ -> Total? in
            var total = finder_total()
            return finder_total_of(self.finder, folder.path, &total) ? Total(total) : nil
        } ?? nil
    }

    /// All that is right in this folder, the biggest first. The size of a folder is that of all that is in it.
    public func contents(of folder: URL) async -> Results? {
        await list(.biggest, filter: Filter(below: folder, directly: true), most: .max)
    }

    /// The biggest or the most recently changed ones of everything, without anything typed. With a `kind` in the filter it
    /// is only files or only folders, which are as large as all that is in them. `nil` if the task was cancelled.
    public func list(_ order: Order, filter: Filter = Filter(), most: Int = 100) async -> Results? {
        await elsewhere { stop in
            self.results(filter, stop) { finder_list(self.finder, order.rawValue, &$0, max(most, 0)) }
        }
    }

    /// The same on this thread. It mostly takes well under a millisecond, but up to a few tenths of a second if someone
    /// pastes a page of text. So not on the main thread.
    public func search(_ typed: String, filter: Filter = Filter(), most: Int = 200) -> Results {
        search(typed, filter: filter, most: most, stop: nil)
    }

    /// Reads all files that may be the same and compares them, which can take minutes. When the task is cancelled it ends at
    /// once, and this is `nil`, as it is when the list isn't loaded: wait until `status.state` is `.ready`.
    ///
    /// Hard links to one file are no duplicates, and files that are only in the cloud aren't fetched.
    ///
    /// - Parameters:
    ///   - filter: Where to look, and for what. Empty files are all the same, unless `minimumSize` is 1.
    ///   - progress: From 0 to 1, up to ten times a second, on any thread.
    public func duplicates(
        filter: Filter = Filter(minimumSize: 1), progress: @escaping @Sendable (Double) -> Void = { _ in }
    ) async -> Duplicates? {
        await elsewhere(slowly: true) { stop -> Duplicates? in
            let progress = Progress(progress)
            let found = self.with(filter, stop) { only in
                finder_find_duplicates(
                    self.finder, &only,
                    { context, done, all in
                        let progress = Unmanaged<Progress>.fromOpaque(context!).takeUnretainedValue()
                        progress.tell(all == 0 ? 1 : Double(done) / Double(all))
                    }, Unmanaged.passUnretained(progress).toOpaque())
            }
            withExtendedLifetime(progress) {}
            guard let found else { return nil }
            defer { finder_duplicates_free(found) }
            var count = 0
            let first = finder_duplicates_groups(found, &count)
            let groups = UnsafeBufferPointer(start: first, count: count).map { group in
                Duplicates.Group(
                    size: Int(clamping: group.size),
                    paths: UnsafeBufferPointer(start: group.paths, count: group.count).map { String(cString: $0!) },
                    room: Int(clamping: group.room))
            }
            return Duplicates(groups: groups, skipped: Int(clamping: finder_duplicates_skipped(found)))
        } ?? nil
    }

    private func search(_ typed: String, filter: Filter, most: Int, stop: Stop?) -> Results {
        results(filter, stop) { finder_search(finder, typed, &$0, max(most, 0)) }
    }

    /// What `find` finds with this filter.
    private func with(_ filter: Filter, _ stop: Stop?, _ find: (inout finder_filter) -> OpaquePointer?) -> OpaquePointer? {
        defer { withExtendedLifetime(stop) {} }
        var only = finder_filter()
        only.directly = filter.directly ? 1 : 0
        only.no_programs = filter.hasPrograms ? 0 : 1
        only.likely = filter.isLikely ? 1 : 0
        only.no_hidden = filter.hasHidden ? 0 : 1
        only.stop = UnsafePointer(stop?.flag)
        only.kind = filter.kind?.rawValue ?? 0
        only.min_size = UInt64(max(filter.minimumSize, 0))
        only.smaller_than = filter.maximumSize.map { UInt64(max($0, 0)) + 1 } ?? 0
        only.changed_since = Int64(filter.changedSince?.timeIntervalSince1970 ?? 0)
        only.unchanged_since = Int64(filter.unchangedSince?.timeIntervalSince1970 ?? 0)
        guard let below = filter.below?.path else { return find(&only) }
        return below.withCString {
            only.below = $0
            return find(&only)
        }
    }

    private func results(_ filter: Filter, _ stop: Stop?, _ find: (inout finder_filter) -> OpaquePointer?) -> Results {
        let results = with(filter, stop, find)
        defer { finder_results_free(results) }
        var count = 0
        let first = finder_results_hits(results, &count)
        let totals = finder_results_totals(results)
        let hits = UnsafeBufferPointer(start: first, count: count).enumerated().map { n, hit in
            Hit(
                path: String(cString: hit.path), kind: Kind(rawValue: hit.kind) ?? .other, size: Int(clamping: hit.size),
                modified: Date(timeIntervalSince1970: TimeInterval(hit.modified)), nameStart: hit.name_start,
                marks: UnsafeBufferPointer(start: hit.marks, count: hit.mark_count).map { $0.start..<$0.end },
                total: totals.map { Total($0[n]) })
        }
        return Results(hits: hits, more: finder_results_more(results), isPartial: finder_results_partial(results))
    }
}
