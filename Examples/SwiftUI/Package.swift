// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "SearchExample",
    platforms: [.macOS(.v13)],
    dependencies: [.package(name: "FileSearch", path: "../..")],
    targets: [.executableTarget(name: "SearchExample", dependencies: ["FileSearch"])]
)
