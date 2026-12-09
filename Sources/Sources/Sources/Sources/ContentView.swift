import SwiftUI
import UIKit
import UniformTypeIdentifiers

struct SavedLuauFile: Identifiable, Codable, Equatable {
    var id = UUID()
    var name: String
    var code: String
    var updatedAt = Date()
}

private struct LuauTextDocument: FileDocument {
    static var readableContentTypes: [UTType] { [.plainText] }
    var text: String

    init(text: String = "") { self.text = text }

    init(configuration: ReadConfiguration) throws {
        if let data = configuration.file.regularFileContents,
           let content = String(data: data, encoding: .utf8) {
            self.text = content
        } else {
            self.text = ""
        }
    }

    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        FileWrapper(regularFileWithContents: Data(text.utf8))
    }
}

private struct DocumentFilePicker: UIViewControllerRepresentable {
    let onPick: (URL) -> Void
    let onCancel: () -> Void

    func makeCoordinator() -> Coordinator {
        Coordinator(onPick: onPick, onCancel: onCancel)
    }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.item], asCopy: true)
        picker.delegate = context.coordinator
        picker.allowsMultipleSelection = false
        return picker
    }

    func updateUIViewController(_ uiViewController: UIDocumentPickerViewController, context: Context) {}

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let onPick: (URL) -> Void
        let onCancel: () -> Void

        init(onPick: @escaping (URL) -> Void, onCancel: @escaping () -> Void) {
            self.onPick = onPick
            self.onCancel = onCancel
        }

        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            guard let url = urls.first else {
                onCancel()
                return
            }
            onPick(url)
        }

        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            onCancel()
        }
    }
}

private struct LuauExecutionOutput: Sendable {
    let success: Bool
    let hasGui: Bool
    let elapsedMs: Double
    let output: String
    let errorMessage: String
}

private final class LuauVMController: ObservableObject, @unchecked Sendable {
    private let queue = DispatchQueue(label: "com.luaustudio.vm.serial")
    private var sessionPtr: UnsafeMutableRawPointer?

    deinit {
        if let ptr = sessionPtr {
            luau_session_destroy(ptr)
        }
    }

    func run(code: String, timeoutMs: Int32) async -> (LuauExecutionOutput, RbxGuiSnapshot) {
        await withCheckedContinuation { continuation in
            queue.async {
                if let old = self.sessionPtr {
                    luau_session_destroy(old)
                    self.sessionPtr = nil
                }

                var rawRes = LuauRunResult(success: 0, has_gui: 0, elapsed_ms: 0, output: nil, error_message: nil)
                let newPtr = code.withCString { cStr in
                    luau_session_create(cStr, timeoutMs, &rawRes)
                }
                self.sessionPtr = newPtr

                let outStr = rawRes.output.map { String(cString: $0) } ?? ""
                let errStr = rawRes.error_message.map { String(cString: $0) } ?? ""
                let exec = LuauExecutionOutput(
                    success: rawRes.success != 0,
                    hasGui: rawRes.has_gui != 0,
                    elapsedMs: rawRes.elapsed_ms,
                    output: outStr,
                    errorMessage: errStr
                )
                free_luau_result(rawRes)

                let snapshot = self.fetchSnapshotLocked()
                continuation.resume(returning: (exec, snapshot))
            }
        }
    }

    func fireEvent(nodeId: Int32, eventName: String, arg: String) async -> (LuauExecutionOutput, RbxGuiSnapshot) {
        await withCheckedContinuation { continuation in
            queue.async {
                guard let ptr = self.sessionPtr else {
                    continuation.resume(returning: (
                        LuauExecutionOutput(success: false, hasGui: false, elapsedMs: 0, output: "", errorMessage: "Phiên VM chưa chạy."),
                        RbxGuiSnapshot(screens: [])
                    ))
                    return
                }

                let rawRes = eventName.withCString { evPtr in
                    arg.withCString { argPtr in
                        luau_session_fire_event(ptr, nodeId, evPtr, argPtr, 3000)
                    }
                }

                let outStr = rawRes.output.map { String(cString: $0) } ?? ""
                let errStr = rawRes.error_message.map { String(cString: $0) } ?? ""
                let exec = LuauExecutionOutput(
                    success: rawRes.success != 0,
                    hasGui: rawRes.has_gui != 0,
                    elapsedMs: rawRes.elapsed_ms,
                    output: outStr,
                    errorMessage: errStr
                )
                free_luau_result(rawRes)

                let snapshot = self.fetchSnapshotLocked()
                continuation.resume(returning: (exec, snapshot))
            }
        }
    }

    private func fetchSnapshotLocked() -> RbxGuiSnapshot {
        guard let ptr = sessionPtr,
              let jsonPtr = luau_session_get_gui_json(ptr) else {
            return RbxGuiSnapshot(screens: [])
        }
        defer { free_luau_cstr(jsonPtr) }
        let jsonStr = String(cString: jsonPtr)
        guard let data = jsonStr.data(using: .utf8),
              let decoded = try? JSONDecoder().decode(RbxGuiSnapshot.self, from: data) else {
            return RbxGuiSnapshot(screens: [])
        }
        return decoded
    }
}

private enum LuauSamples {
    static let all: [(title: String, code: String)] = [
        (
            "Mẫu Roblox Hub GUI (Bấm tương tác thật)",
            """
            local Players = game:GetService("Players")
            local TweenService = game:GetService("TweenService")

            local screenGui = Instance.new("ScreenGui")
            screenGui.Name = "DemoHubUI"
            screenGui.Parent = Players.LocalPlayer.PlayerGui

            local main = Instance.new("Frame")
            main.Size = UDim2.new(0, 330, 0, 380)
            main.Position = UDim2.new(0.5, 0, 0.5, 0)
            main.AnchorPoint = Vector2.new(0.5, 0.5)
            main.BackgroundColor3 = Color3.fromRGB(22, 25, 34)
            main.Parent = screenGui

            Instance.new("UICorner", main).CornerRadius = UDim.new(0, 14)

            local mainStroke = Instance.new("UIStroke", main)
            mainStroke.Color = Color3.fromRGB(70, 130, 255)
            mainStroke.Thickness = 1.5

            local header = Instance.new("Frame", main)
            header.Size = UDim2.new(1, 0, 0, 48)
            header.BackgroundColor3 = Color3.fromRGB(35, 95, 220)
            Instance.new("UICorner", header).CornerRadius = UDim.new(0, 14)

            local grad = Instance.new("UIGradient", header)
            grad.Color = ColorSequence.new(Color3.fromRGB(56, 128, 255), Color3.fromRGB(122, 68, 245))
            grad.Rotation = 35

            local title = Instance.new("TextLabel", header)
            title.Size = UDim2.new(1, -56, 1, 0)
            title.Position = UDim2.new(0, 14, 0, 0)
            title.BackgroundTransparency = 1
            title.Text = "Luau Studio • Hub Preview"
            title.TextColor3 = Color3.fromRGB(255, 255, 255)
            title.Font = Enum.Font.GothamBold
            title.TextSize = 16
            title.TextXAlignment = Enum.TextXAlignment.Left

            local closeBtn = Instance.new("TextButton", header)
            closeBtn.Size = UDim2.new(0, 30, 0, 30)
            closeBtn.Position = UDim2.new(1, -10, 0.5, 0)
            closeBtn.AnchorPoint = Vector2.new(1, 0.5)
            closeBtn.BackgroundColor3 = Color3.fromRGB(235, 75, 85)
            closeBtn.Text = "X"
            closeBtn.TextColor3 = Color3.fromRGB(255, 255, 255)
            closeBtn.Font = Enum.Font.GothamBold
            closeBtn.TextSize = 14
            Instance.new("UICorner", closeBtn).CornerRadius = UDim.new(0, 8)

            local scroll = Instance.new("ScrollingFrame", main)
            scroll.Size = UDim2.new(1, -20, 1, -104)
            scroll.Position = UDim2.new(0, 10, 0, 56)
            scroll.BackgroundTransparency = 1
            scroll.CanvasSize = UDim2.new(0, 0, 0, 320)

            local list = Instance.new("UIListLayout", scroll)
            list.Padding = UDim.new(0, 10)
            list.SortOrder = Enum.SortOrder.LayoutOrder

            local statusLabel = Instance.new("TextLabel", main)
            statusLabel.Size = UDim2.new(1, -20, 0, 34)
            statusLabel.Position = UDim2.new(0, 10, 1, -42)
            statusLabel.BackgroundColor3 = Color3.fromRGB(30, 34, 46)
            statusLabel.Text = "Trạng thái: Sẵn sàng (thử bấm các nút!)"
            statusLabel.TextColor3 = Color3.fromRGB(160, 220, 255)
            statusLabel.Font = Enum.Font.GothamMedium
            statusLabel.TextSize = 12
            Instance.new("UICorner", statusLabel).CornerRadius = UDim.new(0, 8)

            local function addToggle(labelText: string, order: number)
                local enabled = false
                local row = Instance.new("TextButton", scroll)
                row.Size = UDim2.new(1, 0, 0, 44)
                row.LayoutOrder = order
                row.BackgroundColor3 = Color3.fromRGB(34, 38, 52)
                row.Text = `  {labelText}: TẮT`
                row.TextColor3 = Color3.fromRGB(235, 240, 250)
                row.Font = Enum.Font.GothamSemibold
                row.TextSize = 14
                row.TextXAlignment = Enum.TextXAlignment.Left
                Instance.new("UICorner", row).CornerRadius = UDim.new(0, 10)

                local badge = Instance.new("Frame", row)
                badge.Size = UDim2.new(0, 42, 0, 22)
                badge.Position = UDim2.new(1, -12, 0.5, 0)
                badge.AnchorPoint = Vector2.new(1, 0.5)
                badge.BackgroundColor3 = Color3.fromRGB(80, 85, 100)
                Instance.new("UICorner", badge).CornerRadius = UDim.new(1, 0)

                row.MouseButton1Click:Connect(function()
                    enabled = not enabled
                    row.Text = if enabled then `  {labelText}: BẬT` else `  {labelText}: TẮT`
                    TweenService:Create(badge, TweenInfo.new(0.2), {
                        BackgroundColor3 = if enabled then Color3.fromRGB(46, 204, 113) else Color3.fromRGB(80, 85, 100)
                    }):Play()
                    statusLabel.Text = `{labelText} -> {if enabled then "ĐÃ BẬT" else "ĐÃ TẮT"}`
                    print(statusLabel.Text)
                end)
            end

            addToggle("Auto Farm Level", 1)
            addToggle("ESP Player", 2)
            addToggle("Fast Attack", 3)

            local speedBox = Instance.new("TextBox", scroll)
            speedBox.Size = UDim2.new(1, 0, 0, 40)
            speedBox.LayoutOrder = 4
            speedBox.BackgroundColor3 = Color3.fromRGB(28, 31, 43)
            speedBox.PlaceholderText = "Nhập tốc độ chạy (vd: 50)..."
            speedBox.TextColor3 = Color3.fromRGB(255, 255, 255)
            speedBox.Font = Enum.Font.Gotham
            speedBox.TextSize = 13
            Instance.new("UICorner", speedBox).CornerRadius = UDim.new(0, 10)
            Instance.new("UIPadding", speedBox).PaddingLeft = UDim.new(0, 12)

            speedBox.FocusLost:Connect(function()
                statusLabel.Text = `Đã đặt tốc độ: {speedBox.Text}`
                print(statusLabel.Text)
            end)

            local clicks = 0
            local actionBtn = Instance.new("TextButton", scroll)
            actionBtn.Size = UDim2.new(1, 0, 0, 44)
            actionBtn.LayoutOrder = 5
            actionBtn.BackgroundColor3 = Color3.fromRGB(66, 133, 244)
            actionBtn.Text = "Test Click (0 lần)"
            actionBtn.TextColor3 = Color3.fromRGB(255, 255, 255)
            actionBtn.Font = Enum.Font.GothamBold
            actionBtn.TextSize = 14
            Instance.new("UICorner", actionBtn).CornerRadius = UDim.new(0, 10)

            actionBtn.MouseButton1Click:Connect(function()
                clicks += 1
                actionBtn.Text = `Test Click ({clicks} lần)`
                statusLabel.Text = `Bạn vừa bấm nút lần thứ {clicks}`
                print(`Click #{clicks}`)
            end)

            closeBtn.MouseButton1Click:Connect(function()
                scroll.Visible = not scroll.Visible
                closeBtn.Text = if scroll.Visible then "X" else "+"
                main.Size = if scroll.Visible then UDim2.new(0, 330, 0, 380) else UDim2.new(0, 330, 0, 96)
            end)

            print("Đã khởi tạo DemoHubUI thành công!")
            """
        ),
        (
            "Luau thuần (Types + Buffer)",
            """
            local b = buffer.create(16)
            buffer.writeu32(b, 0, 0xCAFEBABE)
            buffer.writestring(b, 4, "Luau iOS!")

            print(string.format("Hex: 0x%X", buffer.readu32(b, 0)))
            print("Chuỗi:", buffer.readstring(b, 4, 9))
            return "OK"
            """
        )
    ]
}

struct ContentView: View {
    @State private var selectedTab = 0
    @State private var code: String = LuauSamples.all[0].code
    @State private var currentFileName = "hub_gui.luau"
    @State private var timeoutSeconds = 5

    @State private var isRunning = false
    @State private var execOutput: LuauExecutionOutput?
    @State private var guiSnapshot = RbxGuiSnapshot(screens: [])
    @State private var backdrop: RbxBackdropStyle = .robloxDark
    @State private var showFullscreenGui = false

    @State private var savedFiles: [SavedLuauFile] = []
    @State private var showSaveAlert = false
    @State private var newFileName = ""
    @State private var showExporter = false
    @State private var showImporter = false
    @State private var exportDoc = LuauTextDocument()
    @State private var toastText: String?

    @StateObject private var vmController = LuauVMController()

    private let storageKey = "luau_studio_saved_files_v2"
    private let quickTokens = ["local ", "Instance.new(\"\")", "UDim2.new()", "Color3.fromRGB()", "function ", "end", "+=", "`{}`"]

    var body: some View {
        TabView(selection: $selectedTab) {
            editorTab
                .tabItem {
                    Label("Code Luau", systemImage: "chevron.left.forwardslash.chevron.right")
                }
                .tag(0)

            guiPreviewTab
                .tabItem {
                    Label("Xem GUI", systemImage: "macwindow")
                }
                .badge(guiSnapshot.screens.count)
                .tag(1)

            filesTab
                .tabItem {
                    Label("Tệp đã lưu", systemImage: "folder.fill")
                }
                .tag(2)
        }
        .overlay(alignment: .top) {
            if let toast = toastText {
                Text(toast)
                    .font(.footnote.weight(.semibold))
                    .foregroundStyle(.white)
                    .padding(.horizontal, 14)
                    .padding(.vertical, 8)
                    .background(.black.opacity(0.85), in: Capsule())
                    .padding(.top, 10)
            }
        }
        .animation(.easeInOut(duration: 0.2), value: toastText)
        .onAppear(perform: loadFiles)
        .fullScreenCover(isPresented: $showFullscreenGui) {
            fullscreenGuiOverlay
        }
        .sheet(isPresented: $showImporter) {
            DocumentFilePicker(
                onPick: { url in
                    showImporter = false
                    importScript(from: url)
                },
                onCancel: {
                    showImporter = false
                }
            )
            .ignoresSafeArea()
        }
        .alert("Lưu tệp Luau", isPresented: $showSaveAlert) {
            TextField("Tên tệp (vd: gui.luau)", text: $newFileName)
            Button("Hủy", role: .cancel) {}
            Button("Lưu") { saveCurrentScript() }
        }
    }

    private var editorTab: some View {
        NavigationStack {
            VStack(spacing: 10) {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 6) {
                        ForEach(quickTokens, id: \.self) { token in
                            Button(token.trimmingCharacters(in: .whitespaces)) {
                                code += token
                            }
                            .font(.system(.caption, design: .monospaced).weight(.semibold))
                            .padding(.horizontal, 9)
                            .padding(.vertical, 6)
                            .background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 8))
                        }
                    }
                    .padding(.horizontal)
                }

                TextEditor(text: $code)
                    .font(.system(size: 13, design: .monospaced))
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
                    .padding(8)
                    .background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 12))
                    .overlay(
                        RoundedRectangle(cornerRadius: 12)
                            .stroke(Color.blue.opacity(0.25), lineWidth: 1)
                    )
                    .padding(.horizontal)

                HStack(spacing: 10) {
                    Button {
                        hideKeyboard()
                        runLuau(autoOpenGui: true)
                    } label: {
                        HStack(spacing: 8) {
                            if isRunning {
                                ProgressView().tint(.white)
                                Text("Đang chạy...")
                            } else {
                                Image(systemName: "play.fill")
                                Text("Chạy & Xem GUI")
                            }
                        }
                        .font(.headline)
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 12)
                        .background(isRunning ? Color.gray : Color.green)
                        .foregroundStyle(.white)
                        .clipShape(RoundedRectangle(cornerRadius: 12))
                    }
                    .disabled(isRunning)

                    Menu {
                        Picker("Giới hạn", selection: $timeoutSeconds) {
                            Text("3 giây").tag(3)
                            Text("5 giây").tag(5)
                            Text("10 giây").tag(10)
                        }
                    } label: {
                        Label("\(timeoutSeconds)s", systemImage: "timer")
                            .font(.subheadline.weight(.semibold))
                            .padding(.horizontal, 12)
                            .padding(.vertical, 12)
                            .background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 12))
                    }
                }
                .padding(.horizontal)

                consoleSection
                    .padding(.horizontal)
                    .padding(.bottom, 8)
            }
            .navigationTitle(currentFileName)
            .navigationBarTitleDisplayMode(.inline)
            .fileExporter(
                isPresented: $showExporter,
                document: exportDoc,
                contentType: .plainText,
                defaultFilename: currentFileName
            ) { result in
                if case .success = result {
                    showToast("Đã xuất file \(currentFileName)")
                }
            }
            .toolbar {
                ToolbarItemGroup(placement: .topBarLeading) {
                    Button {
                        hideKeyboard()
                        showImporter = true
                    } label: {
                        Image(systemName: "folder.badge.plus")
                    }

                    Menu {
                        ForEach(LuauSamples.all, id: \.title) { sample in
                            Button(sample.title) {
                                code = sample.code
                                currentFileName = "sample.luau"
                                execOutput = nil
                            }
                        }
                        Divider()
                        Button {
                            hideKeyboard()
                            DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
                                showImporter = true
                            }
                        } label: {
                            Label("Nhập file .luau / .lua / .txt", systemImage: "doc.badge.plus")
                        }
                        Button {
                            if let pasted = UIPasteboard.general.string, !pasted.isEmpty {
                                code = pasted
                                currentFileName = "clipboard.luau"
                                showToast("Đã dán code từ bộ nhớ tạm")
                            } else {
                                showToast("Bộ nhớ tạm đang trống")
                            }
                        } label: {
                            Label("Dán code từ Clipboard", systemImage: "doc.on.clipboard")
                        }
                        Button {
                            exportDoc = LuauTextDocument(text: code)
                            DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
                                showExporter = true
                            }
                        } label: {
                            Label("Xuất ra file .luau", systemImage: "square.and.arrow.up")
                        }
                    } label: {
                        Image(systemName: "ellipsis.circle")
                    }
                }

                ToolbarItemGroup(placement: .topBarTrailing) {
                    Button {
                        newFileName = currentFileName
                        showSaveAlert = true
                    } label: {
                        Image(systemName: "square.and.arrow.down")
                    }

                    Button { hideKeyboard() } label: {
                        Image(systemName: "keyboard.chevron.compact.down")
                    }
                }
            }
        }
    }

    private var guiPreviewTab: some View {
        NavigationStack {
            VStack(spacing: 10) {
                HStack(spacing: 8) {
                    Picker("Nền", selection: $backdrop) {
                        ForEach(RbxBackdropStyle.allCases) { style in
                            Text(style.rawValue).tag(style)
                        }
                    }
                    .pickerStyle(.segmented)

                    Button {
                        showFullscreenGui = true
                    } label: {
                        Image(systemName: "arrow.up.left.and.arrow.down.right")
                            .font(.subheadline.weight(.semibold))
                            .padding(8)
                            .background(Color.blue.opacity(0.15), in: RoundedRectangle(cornerRadius: 8))
                    }
                    .disabled(guiSnapshot.screens.isEmpty)
                }
                .padding(.horizontal)

                if guiSnapshot.screens.isEmpty {
                    ContentUnavailableView(
                        "Chưa có giao diện GUI",
                        systemImage: "macwindow.badge.plus",
                        description: Text("Chạy một đoạn code Luau tạo ScreenGui / Frame ở tab Code Luau để dựng giao diện tại đây.")
                    )
                    .frame(maxHeight: .infinity)
                } else {
                    RobloxGuiViewport(
                        snapshot: guiSnapshot,
                        backdrop: backdrop,
                        onEvent: handleGuiInteraction
                    )
                    .clipShape(RoundedRectangle(cornerRadius: 16))
                    .overlay(
                        RoundedRectangle(cornerRadius: 16)
                            .stroke(Color.gray.opacity(0.3), lineWidth: 1)
                    )
                    .padding(.horizontal)
                }

                if let out = execOutput {
                    let latestLine = (!out.errorMessage.isEmpty ? out.errorMessage : out.output)
                        .trimmingCharacters(in: .whitespacesAndNewlines)
                        .components(separatedBy: .newlines)
                        .last ?? ""
                    if !latestLine.isEmpty {
                        HStack(spacing: 6) {
                            Image(systemName: out.success ? "terminal.fill" : "exclamationmark.triangle.fill")
                                .foregroundStyle(out.success ? .green : .red)
                            Text(latestLine)
                                .font(.system(.caption, design: .monospaced))
                                .lineLimit(1)
                            Spacer()
                        }
                        .padding(.horizontal, 12)
                        .padding(.vertical, 8)
                        .background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 10))
                        .padding(.horizontal)
                        .padding(.bottom, 6)
                    }
                }
            }
            .navigationTitle("Roblox GUI Preview")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button {
                        runLuau(autoOpenGui: false)
                    } label: {
                        Label("Chạy lại", systemImage: "arrow.clockwise")
                    }
                    .disabled(isRunning)
                }
            }
        }
    }

    private var fullscreenGuiOverlay: some View {
        ZStack(alignment: .topTrailing) {
            RobloxGuiViewport(
                snapshot: guiSnapshot,
                backdrop: backdrop,
                onEvent: handleGuiInteraction
            )
            .ignoresSafeArea()

            Button {
                showFullscreenGui = false
            } label: {
                Image(systemName: "xmark.circle.fill")
                    .font(.title2)
                    .foregroundStyle(.white, .black.opacity(0.6))
                    .padding(14)
            }
        }
    }

    private var consoleSection: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("Console")
                    .font(.caption.weight(.bold))
                    .foregroundStyle(.secondary)

                if let out = execOutput {
                    Text(out.success ? "OK • \(String(format: "%.2f", out.elapsedMs)) ms" : "LỖI • \(String(format: "%.2f", out.elapsedMs)) ms")
                        .font(.caption2.weight(.semibold))
                        .padding(.horizontal, 7)
                        .padding(.vertical, 2)
                        .background((out.success ? Color.green : Color.red).opacity(0.18), in: Capsule())
                        .foregroundStyle(out.success ? .green : .red)
                }

                Spacer()

                if !guiSnapshot.screens.isEmpty {
                    Button("Mở GUI") {
                        selectedTab = 1
                    }
                    .font(.caption.weight(.bold))
                    .foregroundStyle(.blue)
                }

                if let out = execOutput, (!out.output.isEmpty || !out.errorMessage.isEmpty) {
                    Button("Copy") {
                        let combined = [out.output, out.errorMessage].filter { !$0.isEmpty }.joined(separator: "\n")
                        UIPasteboard.general.string = combined
                        showToast("Đã copy Console")
                    }
                    .font(.caption.weight(.semibold))
                }
            }

            ScrollView {
                VStack(alignment: .leading, spacing: 6) {
                    if let out = execOutput {
                        if !out.output.isEmpty {
                            Text(out.output)
                                .font(.system(size: 12, design: .monospaced))
                                .textSelection(.enabled)
                                .frame(maxWidth: .infinity, alignment: .leading)
                        }
                        if !out.errorMessage.isEmpty {
                            Text(out.errorMessage)
                                .font(.system(size: 12, design: .monospaced))
                                .foregroundStyle(.red)
                                .textSelection(.enabled)
                                .frame(maxWidth: .infinity, alignment: .leading)
                        }
                    } else {
                        Text("Nhấn \"Chạy & Xem GUI\" để chạy Luau và dựng giao diện Roblox.")
                            .font(.system(size: 12, design: .monospaced))
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
                }
                .padding(10)
            }
            .frame(height: 145)
            .background(Color(.tertiarySystemBackground), in: RoundedRectangle(cornerRadius: 12))
            .overlay(
                RoundedRectangle(cornerRadius: 12)
                    .stroke(Color.gray.opacity(0.22), lineWidth: 1)
            )
        }
    }

    private var filesTab: some View {
        NavigationStack {
            List {
                if savedFiles.isEmpty {
                    ContentUnavailableView(
                        "Chưa có tệp Luau nào",
                        systemImage: "doc.text",
                        description: Text("Bấm nút lưu ở góc phải tab Code Luau để lưu script của bạn.")
                    )
                } else {
                    ForEach(savedFiles) { file in
                        Button {
                            code = file.code
                            currentFileName = file.name
                            selectedTab = 0
                            showToast("Đã nạp \(file.name)")
                        } label: {
                            VStack(alignment: .leading, spacing: 4) {
                                Text(file.name)
                                    .font(.headline)
                                    .foregroundStyle(.primary)
                                Text("\(file.code.count) ký tự • \(file.updatedAt.formatted(date: .abbreviated, time: .shortened))")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                            .padding(.vertical, 2)
                        }
                    }
                    .onDelete { offsets in
                        savedFiles.remove(atOffsets: offsets)
                        persistFiles()
                    }
                }
            }
            .navigationTitle("Tệp Luau đã lưu")
        }
    }

    private func importScript(from url: URL) {
        let accessed = url.startAccessingSecurityScopedResource()
        defer { if accessed { url.stopAccessingSecurityScopedResource() } }

        do {
            let data = try Data(contentsOf: url)
            var text: String
            if let utf8 = String(data: data, encoding: .utf8) {
                text = utf8
            } else if let utf16 = String(data: data, encoding: .utf16) {
                text = utf16
            } else if let latin1 = String(data: data, encoding: .isoLatin1) {
                text = latin1
            } else {
                text = String(decoding: data, as: UTF8.self)
            }
            if text.hasPrefix("\u{FEFF}") {
                text.removeFirst()
            }
            code = text
            currentFileName = url.lastPathComponent
            execOutput = nil
            showToast("Đã nhập \(currentFileName)")
        } catch {
            showToast("Lỗi đọc file: \(error.localizedDescription)")
        }
    }

    private func runLuau(autoOpenGui: Bool) {
        isRunning = true
        let normalized = code
            .replacingOccurrences(of: "“", with: "\"")
            .replacingOccurrences(of: "”", with: "\"")
            .replacingOccurrences(of: "‘", with: "'")
            .replacingOccurrences(of: "’", with: "'")
            .replacingOccurrences(of: "—", with: "--")

        let timeoutMs = Int32(timeoutSeconds * 1000)

        Task {
            let (result, snapshot) = await vmController.run(code: normalized, timeoutMs: timeoutMs)
            await MainActor.run {
                execOutput = result
                guiSnapshot = snapshot
                isRunning = false
                if autoOpenGui && !snapshot.screens.isEmpty {
                    selectedTab = 1
                }
            }
        }
    }

    private func handleGuiInteraction(nodeId: Int32, eventName: String, arg: String) {
        Task {
            let (result, snapshot) = await vmController.fireEvent(nodeId: nodeId, eventName: eventName, arg: arg)
            await MainActor.run {
                guiSnapshot = snapshot
                if !result.output.isEmpty || !result.errorMessage.isEmpty {
                    let prevOut = execOutput?.output ?? ""
                    let combinedOut = prevOut + result.output
                    execOutput = LuauExecutionOutput(
                        success: result.success,
                        hasGui: result.hasGui,
                        elapsedMs: result.elapsedMs,
                        output: combinedOut,
                        errorMessage: result.errorMessage
                    )
                }
            }
        }
    }

    private func saveCurrentScript() {
        var name = newFileName.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty { name = "script.luau" }
        if !name.hasSuffix(".luau") && !name.hasSuffix(".lua") { name += ".luau" }
        currentFileName = name

        if let idx = savedFiles.firstIndex(where: { $0.name == name }) {
            savedFiles[idx].code = code
            savedFiles[idx].updatedAt = Date()
        } else {
            savedFiles.insert(SavedLuauFile(name: name, code: code), at: 0)
        }
        persistFiles()
        showToast("Đã lưu \(name)")
    }

    private func loadFiles() {
        if let data = UserDefaults.standard.data(forKey: storageKey),
           let decoded = try? JSONDecoder().decode([SavedLuauFile].self, from: data) {
            savedFiles = decoded
        }
    }

    private func persistFiles() {
        if let data = try? JSONEncoder().encode(savedFiles) {
            UserDefaults.standard.set(data, forKey: storageKey)
        }
    }

    private func showToast(_ text: String) {
        toastText = text
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.0) {
            if toastText == text { toastText = nil }
        }
    }

    private func hideKeyboard() {
        UIApplication.shared.sendAction(#selector(UIResponder.resignFirstResponder), to: nil, from: nil, for: nil)
    }
}
