// RawLens for macOS • GPL-3.0-only
import SwiftUI
import AppKit

struct AboutRawLens: View {
    private let mint = Color(red:0.41, green:0.84, blue:0.78)
    private var version: String {
        let bundle=Bundle.main
        let release=bundle.object(forInfoDictionaryKey:"CFBundleShortVersionString") as? String ?? ""
        let build=bundle.object(forInfoDictionaryKey:"CFBundleVersion") as? String ?? ""
        return "版本 \(release) (\(build))  ·  Apple Silicon"
    }
    var body: some View {
        VStack(spacing:0) {
            Image(nsImage:NSApp.applicationIconImage)
                .resizable().interpolation(.high).frame(width:100,height:100)
                .accessibilityHidden(true)
            Text("RawLens").font(.system(size:30,weight:.semibold,design:.rounded)).padding(.top,6)
            Text(version).font(.system(size:12)).foregroundStyle(.secondary).padding(.top,5)
            Button("检查更新"){UpdateController.shared.check()}.controlSize(.small).padding(.top,10)
            Divider().padding(.vertical,16)
            Grid(alignment:.leading,horizontalSpacing:26,verticalSpacing:13) {
                GridRow {
                    Text("macOS 开发者").foregroundStyle(.secondary)
                    Text("Jingtian.W").font(.system(size:16,weight:.semibold)).foregroundStyle(mint).textSelection(.enabled)
                }
                GridRow {
                    Text("RAW 解码器").foregroundStyle(.secondary)
                    Text(RLBanyanName as String).font(.system(size:15,weight:.medium)).textSelection(.enabled)
                        .help("单张照片的「解码器」一栏显示实际使用的路径。不支持的布局自动使用兼容解码。")
                }
                GridRow {
                    Text("RAW 显影").foregroundStyle(.secondary)
                    Text(RLAlderName as String).font(.system(size:15,weight:.medium)).textSelection(.enabled)
                        .help("支持的 Bayer RAW 使用 Metal，保留 CPU 和系统 RAW 路径")
                }
            }.font(.system(size:13))
            Divider().padding(.vertical,20)
            HStack {
                Text("开源软件 · 不提供担保").foregroundStyle(.secondary)
                Spacer()
                Button("许可与声明 · GPL-3.0"){
                    if let dir=Bundle.main.resourceURL {
                        let files=["COPYRIGHT","UPSTREAM","LICENSE","LICENSE.LGPL","LICENSE.CDDL","LICENSE.X3F","LICENSE.libjpeg-turbo.md","README.ijg","THIRD_PARTY.md"].map {dir.appendingPathComponent($0)}
                        NSWorkspace.shared.activateFileViewerSelecting(files)
                    }
                }.buttonStyle(.plain).help("在访达中查看开源许可和第三方声明")
            }.foregroundStyle(mint).tint(mint).font(.system(size:12))
        }
        .padding(.horizontal,34).padding(.top,8).padding(.bottom,24)
        .frame(width:384)
        .background(LinearGradient(colors:[Color(red:0.13,green:0.16,blue:0.18),Color(white:0.115)],startPoint:.top,endPoint:.center))
        .preferredColorScheme(.dark)
    }
}

final class AboutPanel: NSPanel {
    init() {
        super.init(contentRect:.zero,styleMask:[.titled,.closable,.fullSizeContentView],backing:.buffered,defer:false)
        title="关于 RawLens"
        titleVisibility = .hidden
        titlebarAppearsTransparent=true
        isReleasedWhenClosed=false
        isMovableByWindowBackground=true
        animationBehavior = .utilityWindow
        appearance=NSAppearance(named:.darkAqua)
        let host=NSHostingView(rootView:AboutRawLens())
        contentView=host
        setContentSize(host.fittingSize)
        center()
    }
    override func cancelOperation(_ sender: Any?) { close() }
}
