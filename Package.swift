// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "FileSearch",
    platforms: [.macOS(.v13)],
    products: [
        // For apps in Swift.
        .library(name: "FileSearch", targets: ["FileSearch"]),
        // The same without Swift, as `finder.h` has it.
        .library(name: "CFinder", targets: ["CFinder"]),
    ],
    targets: [
        // All of it is C, in one file that has the others as its parts.
        .target(
            name: "CFinder", sources: ["finder.c"],
            linkerSettings: [.linkedFramework("CoreServices", .when(platforms: [.macOS]))]),
        .target(name: "FileSearch", dependencies: ["CFinder"]),
        .executableTarget(name: "try-search", dependencies: ["FileSearch"]),
        .testTarget(name: "FileSearchTests", dependencies: ["FileSearch"]),
    ],
    cLanguageStandard: .gnu11
)
