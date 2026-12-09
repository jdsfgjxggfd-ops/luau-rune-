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

    init(text: String = "") {
        self.text = text
    }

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

private struct LuauExecutionOutput: Sendable {
    let success: Bool
    let elapsedMs: Double
    let output: String
    let errorMessage: String
}

private enum LuauSamples {
    static let all: [(title: String, code: String)] = [
        (
            "Luau chuẩn (Types + Interpolation)",
            """
            -- Kiểm tra cú pháp đặc trưng của Luau
            type PlayerStats = {
                name: string,
                level: number,
                gold: number,
            }

            local player: PlayerStats = {
                name = "Nguyen",
                level = 10,
                gold = 1_500,
            }

            player.gold += 250
            local rank = if player.level >= 10 then "Pro" else "Newbie"

            print(`Xin chào {player.name}! Hạng: {rank} | Vàng: {player.gold}`)

            -- Vòng lặp tổng quát (Generalized Iteration) không cần pairs/ipairs
            local items = { "Kiếm", "Khiên", "Bình máu" }
            for i, item in items do
                if i == 2 then
                    continue
                end
                print(`[{i}] Trang bị: {item}`)
            end

            return "Hoàn tất Luau!"
            """
        ),
        (
            "Buffer & Bit32 (Luau Native)",
            """
            -- Thử nghiệm thư viện buffer và bit32 gốc của Luau
            local b = buffer.create(16)
            buffer.writeu32(b, 0, 0xDEADBEEF)
            buffer.writestring(b, 4, "Luau iOS!")

            local num = buffer.readu32(b, 0)
            local text = buffer.readstring(b, 4, 9)

            print(string.format("Hex đọc từ buffer: 0x%X", num))
            print("Chuỗi trong buffer:", text)
            print("bit32.bxor(0b1100, 0b1010) =", bit32.bxor(0b1100, 0b1010))
            """
        ),
        (
            "Tính Fibonacci & Benchmark",
            """
            local function fib(n: number): number
                if n <= 1 then
                    return n
                end
                local a, b = 0, 1
                for _ = 2, n do
                    a, b = b, a + b
                end
                return b
            end

            local t0 = os.clock()
            local total = 0
            for i = 1, 50 do
                total += fib(i)
            end
            local dt = (os.clock() - t0) * 1000

            print(`fib(50) = {fib(50)}`)
            print(string.format("Thời gian tính: %.3f ms", dt))
            """
        )
    ]
}

struct ContentView: View {
    @State private var selectedTab = 0
    @State private var code: String = LuauSamples.all[0].code
    @State private var currentFileName = "main.luau"
    @State private var timeoutSeconds = 5

    @State private var isRunning = false
    @State private var execOutput: LuauExecutionOutput?

    @State private var savedFiles: [SavedLuauFile] = []
    @State private var showSaveAlert = false
    @State private var newFileName = ""
    @State private var showExporter = false
    @State private var showImporter = false
    @State private var exportDoc = LuauTextDocument()
    @State private var toastText: String?

    private let storageKey = "luau_studio_saved_files_v1"
    private let quickTokens = ["local ", "function ", "end", "if ", "then", "else", "+=", "->", "\"\"", "{}", "()", "`{}`"]

    var body: some View {
        TabView(selection: $selectedTab) {
            editorTab
                .tabItem {
                    Label("Chạy Luau", systemImage: "play.square.fill")
                }
                .tag(0)

            filesTab
                .tabItem {
                    Label("Tệp đã lưu", systemImage: "folder.fill")
                }
                .tag(1)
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
        .fileImporter(
            isPresented: $showImporter,
            allowedContentTypes: [.plainText, .sourceCode, .item]
        ) { result in
            if case .success(let url) = result {
                let accessed = url.startAccessingSecurityScopedResource()
                defer { if accessed { url.stopAccessingSecurityScopedResource() } }
                if let text = try? String(contentsOf: url, encoding: .utf8) {
                    code = text
                    currentFileName = url.lastPathComponent
                    showToast("Đã mở \(currentFileName)")
                }
            }
        }
        .alert("Lưu tệp Luau", isPresented: $showSaveAlert) {
            TextField("Tên tệp (vd: test.luau)", text: $newFileName)
            Button("Hủy", role: .cancel) {}
            Button("Lưu") { saveCurrentScript() }
        }
    }

    // MARK: - Tab 1: Editor & Console

    private var editorTab: some View {
        NavigationStack {
            VStack(spacing: 10) {
                // Thanh công cụ nhanh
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

                // Khung soạn thảo Luau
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

                // Hàng nút chạy + giới hạn thời gian
                HStack(spacing: 10) {
                    Button {
                        hideKeyboard()
                        runLuau()
                    } label: {
                        HStack(spacing: 8) {
                            if isRunning {
                                ProgressView().tint(.white)
                                Text("Đang chạy...")
                            } else {
                                Image(systemName: "play.fill")
                                Text("Chạy Luau")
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
                        Picker("Giới hạn thời gian", selection: $timeoutSeconds) {
                            Text("2 giây").tag(2)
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

                // Khu vực Console Output
                consoleSection
                    .padding(.horizontal)
                    .padding(.bottom, 8)
            }
            .navigationTitle(currentFileName)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItemGroup(placement: .topBarLeading) {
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
                            showImporter = true
                        } label: {
                            Label("Mở file .luau từ máy", systemImage: "doc.badge.plus")
                        }
                        Button {
                            exportDoc = LuauTextDocument(text: code)
                            showExporter = true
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

                    Button {
                        hideKeyboard()
                    } label: {
                        Image(systemName: "keyboard.chevron.compact.down")
                    }
                }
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

                if let out = execOutput, (!out.output.isEmpty || !out.errorMessage.isEmpty) {
                    Button("Copy") {
                        let combined = [out.output, out.errorMessage].filter { !$0.isEmpty }.joined(separator: "\n")
                        UIPasteboard.general.string = combined
                        showToast("Đã copy kết quả Console")
                    }
                    .font(.caption.weight(.semibold))

                    Button("Xóa") {
                        execOutput = nil
                    }
                    .font(.caption)
                    .foregroundStyle(.secondary)
                }
            }

            ScrollView {
                VStack(alignment: .leading, spacing: 6) {
                    if let out = execOutput {
                        if !out.output.isEmpty {
                            Text(out.output)
                                .font(.system(size: 12, design: .monospaced))
                                .foregroundStyle(.primary)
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
                        if out.output.isEmpty && out.errorMessage.isEmpty {
                            Text("(Chạy xong, không có output)")
                                .font(.system(size: 12, design: .monospaced))
                                .foregroundStyle(.secondary)
                        }
                    } else {
                        Text("Nhấn \"Chạy Luau\" để thực thi bằng Luau VM chính thức.")
                            .font(.system(size: 12, design: .monospaced))
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
                }
                .padding(10)
            }
            .frame(height: 170)
            .background(Color(.tertiarySystemBackground), in: RoundedRectangle(cornerRadius: 12))
            .overlay(
                RoundedRectangle(cornerRadius: 12)
                    .stroke(Color.gray.opacity(0.22), lineWidth: 1)
            )
        }
    }

    // MARK: - Tab 2: Saved Files

    private var filesTab: some View {
        NavigationStack {
            List {
                if savedFiles.isEmpty {
                    ContentUnavailableView(
                        "Chưa có tệp Luau nào",
                        systemImage: "doc.text",
                        description: Text("Bấm nút lưu ở góc trên bên phải màn hình Chạy Luau để lưu script của bạn.")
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

    // MARK: - Execution & Persistence

    private func runLuau() {
        isRunning = true
        // Chuẩn hóa dấu ngoặc cong do bàn phím iOS tự đổi
        let normalized = code
            .replacingOccurrences(of: "“", with: "\"")
            .replacingOccurrences(of: "”", with: "\"")
            .replacingOccurrences(of: "‘", with: "'")
            .replacingOccurrences(of: "’", with: "'")
            .replacingOccurrences(of: "—", with: "--")

        let timeoutMs = Int32(timeoutSeconds * 1000)

        Task.detached(priority: .userInitiated) {
            let result: LuauExecutionOutput = normalized.withCString { cStr in
                let raw = run_luau_script(cStr, timeoutMs)
                defer { free_luau_result(raw) }
                let outStr = raw.output.map { String(cString: $0) } ?? ""
                let errStr = raw.error_message.map { String(cString: $0) } ?? ""
                return LuauExecutionOutput(
                    success: raw.success != 0,
                    elapsedMs: raw.elapsed_ms,
                    output: outStr,
                    errorMessage: errStr
                )
            }

            await MainActor.run {
                execOutput = result
                isRunning = false
            }
        }
    }

    private func saveCurrentScript() {
        var name = newFileName.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty { name = "script.luau" }
        if !name.hasSuffix(".luau") && !name.hasSuffix(".lua") {
            name += ".luau"
        }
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
