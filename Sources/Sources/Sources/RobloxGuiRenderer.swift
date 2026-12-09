import SwiftUI

struct RbxGuiSnapshot: Codable, Sendable {
    let screens: [RbxGuiNode]
}

struct RbxStroke: Codable, Sendable, Equatable {
    let color: [Double]
    let thickness: Double
    let transparency: Double
}

struct RbxGradientStop: Codable, Sendable, Equatable {
    let time: Double
    let color: [Double]
}

struct RbxGradient: Codable, Sendable, Equatable {
    let rotation: Double
    let stops: [RbxGradientStop]
}

struct RbxListLayout: Codable, Sendable, Equatable {
    let direction: String
    let padding: [Double]
    let hAlign: String
    let vAlign: String
    let sortOrder: String
}

struct RbxGridLayout: Codable, Sendable, Equatable {
    let cellSize: [Double]
    let cellPadding: [Double]
    let hAlign: String
    let vAlign: String
    let sortOrder: String
}

struct RbxGuiNode: Codable, Identifiable, Sendable, Equatable {
    let id: Int32
    let className: String
    let name: String
    let visible: Bool
    let zIndex: Int
    let layoutOrder: Int
    let clipsDescendants: Bool
    let rotation: Double
    let size: [Double]
    let position: [Double]
    let anchorPoint: [Double]
    let bgColor: [Double]
    let bgTransparency: Double
    let borderSize: Double
    let borderColor: [Double]
    let text: String
    let placeholderText: String
    let textColor: [Double]
    let textTransparency: Double
    let textSize: Double
    let textScaled: Bool
    let textWrapped: Bool
    let font: String
    let textXAlign: String
    let textYAlign: String
    let image: String
    let imageColor: [Double]
    let imageTransparency: Double
    let canvasSize: [Double]
    let scrollingDirection: String
    let automaticSize: String
    let corner: [Double]?
    let stroke: RbxStroke?
    let padding: [Double]?
    let gradient: RbxGradient?
    let listLayout: RbxListLayout?
    let gridLayout: RbxGridLayout?
    let aspectRatio: Double?
    let uiScale: Double?
    let clickable: Bool
    let children: [RbxGuiNode]
}

enum RbxBackdropStyle: String, CaseIterable, Identifiable {
    case robloxDark = "Nền Roblox"
    case baseplate = "Baseplate"
    case transparent = "Lưới mờ"
    var id: String { rawValue }
}

// MARK: - Helpers chuyển đổi kiểu Roblox sang SwiftUI

private func rbxColor(_ rgb: [Double], transparency: Double = 0) -> Color {
    let r = rgb.count > 0 ? rgb[0] : 1
    let g = rgb.count > 1 ? rgb[1] : 1
    let b = rgb.count > 2 ? rgb[2] : 1
    let alpha = max(0, min(1, 1.0 - transparency))
    return Color(red: r, green: g, blue: b).opacity(alpha)
}

private func evalUDim2(_ arr: [Double], parentSize: CGSize) -> CGSize {
    let sx = arr.count > 0 ? arr[0] : 0
    let ox = arr.count > 1 ? arr[1] : 0
    let sy = arr.count > 2 ? arr[2] : 0
    let oy = arr.count > 3 ? arr[3] : 0
    return CGSize(
        width: max(0, parentSize.width * sx + ox),
        height: max(0, parentSize.height * sy + oy)
    )
}

private func evalPosition(_ arr: [Double], parentSize: CGSize) -> CGPoint {
    let px = arr.count > 0 ? arr[0] : 0
    let pox = arr.count > 1 ? arr[1] : 0
    let py = arr.count > 2 ? arr[2] : 0
    let poy = arr.count > 3 ? arr[3] : 0
    return CGPoint(
        x: parentSize.width * px + pox,
        y: parentSize.height * py + poy
    )
}

private func rbxFont(_ fontName: String, size: Double) -> Font {
    let sz = CGFloat(max(6, size))
    let lower = fontName.lowercased()
    if lower.contains("code") || lower.contains("mono") {
        return .system(size: sz, weight: lower.contains("bold") ? .bold : .regular, design: .monospaced)
    }
    let weight: Font.Weight
    if lower.contains("black") || lower.contains("heavy") {
        weight = .black
    } else if lower.contains("extrabold") {
        weight = .heavy
    } else if lower.contains("semibold") {
        weight = .semibold
    } else if lower.contains("bold") {
        weight = .bold
    } else if lower.contains("medium") {
        weight = .medium
    } else if lower.contains("light") {
        weight = .light
    } else {
        weight = .regular
    }
    let design: Font.Design = (lower.contains("fredoka") || lower.contains("cartoon") || lower.contains("gotham")) ? .rounded : .default
    return .system(size: sz, weight: weight, design: design)
}

private func rbxAlignment(x: String, y: String) -> Alignment {
    let h: HorizontalAlignment = {
        switch x {
        case "Left": return .leading
        case "Right": return .trailing
        default: return .center
        }
    }()
    let v: VerticalAlignment = {
        switch y {
        case "Top": return .top
        case "Bottom": return .bottom
        default: return .center
        }
    }()
    return Alignment(horizontal: h, vertical: v)
}

private func rbxTextAlignment(_ x: String) -> TextAlignment {
    switch x {
    case "Left": return .leading
    case "Right": return .trailing
    default: return .center
    }
}

private func resolveRbxImageURL(_ raw: String) -> URL? {
    let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
    guard !trimmed.isEmpty else { return nil }
    if trimmed.hasPrefix("http://") || trimmed.hasPrefix("https://") {
        return URL(string: trimmed)
    }
    if let range = trimmed.range(of: #"\d{4,}"#, options: .regularExpression) {
        let assetId = String(trimmed[range])
        return URL(string: "https://assetdelivery.roblox.com/v1/asset/?id=\(assetId)")
    }
    return nil
}

private func sortRbxChildren(_ children: [RbxGuiNode], sortOrder: String) -> [RbxGuiNode] {
    if sortOrder == "Name" {
        return children.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }
    return children.sorted {
        if $0.layoutOrder != $1.layoutOrder { return $0.layoutOrder < $1.layoutOrder }
        return $0.id < $1.id
    }
}

private func computePaddingInsets(_ arr: [Double]?, size: CGSize) -> EdgeInsets {
    guard let p = arr, p.count == 8 else { return EdgeInsets() }
    return EdgeInsets(
        top: max(0, size.height * p[0] + p[1]),
        leading: max(0, size.width * p[4] + p[5]),
        bottom: max(0, size.height * p[2] + p[3]),
        trailing: max(0, size.width * p[6] + p[7])
    )
}

// MARK: - Viewport Chính Hiển Thị Giao Diện Roblox

struct RobloxGuiViewport: View {
    let snapshot: RbxGuiSnapshot
    let backdrop: RbxBackdropStyle
    let onEvent: (Int32, String, String) -> Void

    var body: some View {
        GeometryReader { geo in
            ZStack(alignment: .topLeading) {
                backdropView

                ForEach(snapshot.screens) { screen in
                    if screen.visible {
                        RobloxScreenLayer(
                            screen: screen,
                            viewportSize: geo.size,
                            onEvent: onEvent
                        )
                    }
                }
            }
            .frame(width: geo.size.width, height: geo.size.height)
            .clipped()
            .animation(.easeInOut(duration: 0.2), value: snapshot.screens)
        }
    }

    @ViewBuilder
    private var backdropView: some View {
        switch backdrop {
        case .robloxDark:
            LinearGradient(
                colors: [Color(red: 0.08, green: 0.10, blue: 0.14), Color(red: 0.13, green: 0.16, blue: 0.22)],
                startPoint: .topLeading,
                endPoint: .bottomTrailing
            )
        case .baseplate:
            ZStack {
                LinearGradient(
                    colors: [Color(red: 0.45, green: 0.72, blue: 0.96), Color(red: 0.78, green: 0.89, blue: 0.98)],
                    startPoint: .top,
                    endPoint: .center
                )
                VStack {
                    Spacer()
                    Color(red: 0.36, green: 0.38, blue: 0.41)
                        .frame(height: 150)
                }
            }
        case .transparent:
            Color(.secondarySystemBackground)
        }
    }
}

private struct RobloxScreenLayer: View {
    let screen: RbxGuiNode
    let viewportSize: CGSize
    let onEvent: (Int32, String, String) -> Void

    var body: some View {
        ZStack(alignment: .topLeading) {
            if screen.className == "ScreenGui" || screen.className == "Folder" {
                ForEach(screen.children) { child in
                    RobloxNodeView(
                        node: child,
                        parentSize: viewportSize,
                        isManagedByLayout: false,
                        onEvent: onEvent
                    )
                }
            } else {
                RobloxNodeView(
                    node: screen,
                    parentSize: viewportSize,
                    isManagedByLayout: false,
                    onEvent: onEvent
                )
            }
        }
        .frame(width: viewportSize.width, height: viewportSize.height, alignment: .topLeading)
    }
}

private struct RobloxNodeView: View {
    let node: RbxGuiNode
    let parentSize: CGSize
    let isManagedByLayout: Bool
    let onEvent: (Int32, String, String) -> Void

    private var computedSize: CGSize {
        var sz = evalUDim2(node.size, parentSize: parentSize)
        if let ar = node.aspectRatio, ar > 0 {
            if sz.width > 0 && sz.height > 0 {
                let targetH = sz.width / ar
                if targetH <= sz.height {
                    sz.height = targetH
                } else {
                    sz.width = sz.height * ar
                }
            }
        }
        return sz
    }

    private var cornerRadius: CGFloat {
        guard let c = node.corner, c.count >= 2 else { return 0 }
        let minDim = min(computedSize.width, computedSize.height)
        return max(0, CGFloat(minDim * c[0] + c[1]))
    }

    var body: some View {
        if !node.visible {
            EmptyView()
        } else {
            let sz = computedSize
            let pos = evalPosition(node.position, parentSize: parentSize)
            let ax = node.anchorPoint.count > 0 ? node.anchorPoint[0] : 0
            let ay = node.anchorPoint.count > 1 ? node.anchorPoint[1] : 0
            let centerX = pos.x + sz.width * (0.5 - ax)
            let centerY = pos.y + sz.height * (0.5 - ay)

            let core = nodeBox(size: sz)
                .rotationEffect(.degrees(node.rotation))
                .scaleEffect(CGFloat(node.uiScale ?? 1.0))
                .zIndex(Double(node.zIndex))

            if isManagedByLayout {
                core
            } else {
                core.position(x: centerX, y: centerY)
            }
        }
    }

    @ViewBuilder
    private func nodeBox(size: CGSize) -> some View {
        let shape = RoundedRectangle(cornerRadius: cornerRadius, style: .continuous)
        let pad = computePaddingInsets(node.padding, size: size)
        let innerSize = CGSize(
            width: max(0, size.width - pad.leading - pad.trailing),
            height: max(0, size.height - pad.top - pad.bottom)
        )

        let base = ZStack(alignment: .topLeading) {
            // 1. Nền (BackgroundColor3 + UIGradient)
            backgroundFill(shape: shape)

            // 2. Nội dung riêng của từng loại control
            controlContent(innerSize: innerSize, pad: pad)

            // 3. Các node con (Frame, Button, Layout...)
            if node.className == "ScrollingFrame" {
                scrollingChildrenView(innerSize: innerSize, pad: pad)
            } else {
                childrenContainer(innerSize: innerSize, pad: pad)
            }
        }
        .frame(
            width: node.automaticSize == "X" || node.automaticSize == "XY" ? nil : size.width,
            height: node.automaticSize == "Y" || node.automaticSize == "XY" ? nil : size.height,
            alignment: .topLeading
        )
        .clipShape(shape)
        .overlay {
            if let stroke = node.stroke {
                shape.stroke(
                    rbxColor(stroke.color, transparency: stroke.transparency),
                    lineWidth: CGFloat(max(0.5, stroke.thickness))
                )
            } else if node.borderSize > 0 {
                shape.stroke(
                    rbxColor(node.borderColor, transparency: node.bgTransparency),
                    lineWidth: CGFloat(node.borderSize)
                )
            }
        }

        if node.clickable && node.className != "TextBox" {
            base
                .contentShape(shape)
                .onTapGesture {
                    onEvent(node.id, "click", "")
                }
        } else {
            base
        }
    }

    @ViewBuilder
    private func backgroundFill(shape: RoundedRectangle) -> some View {
        if let grad = node.gradient, !grad.stops.isEmpty {
            let rad = grad.rotation * .pi / 180.0
            let dx = cos(rad) * 0.5
            let dy = sin(rad) * 0.5
            let stops = grad.stops.sorted { $0.time < $1.time }.map {
                Gradient.Stop(
                    color: rbxColor($0.color, transparency: node.bgTransparency),
                    location: CGFloat(max(0, min(1, $0.time)))
                )
            }
            shape.fill(
                LinearGradient(
                    gradient: Gradient(stops: stops),
                    startPoint: UnitPoint(x: 0.5 - dx, y: 0.5 - dy),
                    endPoint: UnitPoint(x: 0.5 + dx, y: 0.5 + dy)
                )
            )
        } else {
            shape.fill(rbxColor(node.bgColor, transparency: node.bgTransparency))
        }
    }

    @ViewBuilder
    private func controlContent(innerSize: CGSize, pad: EdgeInsets) -> some View {
        switch node.className {
        case "TextLabel", "TextButton":
            Text(node.text)
                .font(rbxFont(node.font, size: node.textScaled ? max(10, innerSize.height * 0.55) : node.textSize))
                .foregroundStyle(rbxColor(node.textColor, transparency: node.textTransparency))
                .multilineTextAlignment(rbxTextAlignment(node.textXAlign))
                .lineLimit(node.textWrapped ? nil : 1)
                .minimumScaleFactor(node.textScaled ? 0.35 : 1.0)
                .padding(pad)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: rbxAlignment(x: node.textXAlign, y: node.textYAlign))

        case "TextBox":
            RbxTextBoxView(node: node, pad: pad, onEvent: onEvent)

        case "ImageLabel", "ImageButton":
            if let imgURL = resolveRbxImageURL(node.image) {
                AsyncImage(url: imgURL) { phase in
                    switch phase {
                    case .success(let image):
                        image
                            .resizable()
                            .scaledToFit()
                            .opacity(max(0, min(1, 1.0 - node.imageTransparency)))
                    default:
                        Image(systemName: "photo")
                            .foregroundStyle(rbxColor(node.imageColor, transparency: node.imageTransparency).opacity(0.6))
                    }
                }
                .padding(pad)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }

        default:
            EmptyView()
        }
    }

    @ViewBuilder
    private func scrollingChildrenView(innerSize: CGSize, pad: EdgeInsets) -> some View {
        let axes: Axis.Set = {
            switch node.scrollingDirection {
            case "X": return .horizontal
            case "XY": return [.horizontal, .vertical]
            default: return .vertical
            }
        }()
        let canvas = evalUDim2(node.canvasSize, parentSize: innerSize)
        let effectiveCanvas = CGSize(
            width: max(innerSize.width, canvas.width),
            height: max(innerSize.height, canvas.height)
        )

        ScrollView(axes, showsIndicators: true) {
            if node.listLayout != nil || node.gridLayout != nil {
                childrenContainer(innerSize: innerSize, pad: pad)
            } else {
                childrenContainer(innerSize: effectiveCanvas, pad: pad)
                    .frame(width: effectiveCanvas.width, height: effectiveCanvas.height, alignment: .topLeading)
            }
        }
    }

    @ViewBuilder
    private func childrenContainer(innerSize: CGSize, pad: EdgeInsets) -> some View {
        if node.children.isEmpty {
            EmptyView()
        } else if let list = node.listLayout {
            let ordered = sortRbxChildren(node.children.filter(\.visible), sortOrder: list.sortOrder)
            let isHoriz = list.direction == "Horizontal"
            let padScale = list.padding.count > 0 ? list.padding[0] : 0
            let padOffset = list.padding.count > 1 ? list.padding[1] : 0
            let spacing = CGFloat(max(0, (isHoriz ? innerSize.width : innerSize.height) * padScale + padOffset))

            if isHoriz {
                let vAlign: VerticalAlignment = list.vAlign == "Center" ? .center : (list.vAlign == "Bottom" ? .bottom : .top)
                HStack(alignment: vAlign, spacing: spacing) {
                    ForEach(ordered) { child in
                        RobloxNodeView(node: child, parentSize: innerSize, isManagedByLayout: true, onEvent: onEvent)
                    }
                }
                .padding(pad)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: rbxAlignment(x: list.hAlign, y: list.vAlign))
            } else {
                let hAlign: HorizontalAlignment = list.hAlign == "Center" ? .center : (list.hAlign == "Right" ? .trailing : .leading)
                VStack(alignment: hAlign, spacing: spacing) {
                    ForEach(ordered) { child in
                        RobloxNodeView(node: child, parentSize: innerSize, isManagedByLayout: true, onEvent: onEvent)
                    }
                }
                .padding(pad)
                .frame(maxWidth: .infinity, alignment: rbxAlignment(x: list.hAlign, y: list.vAlign))
            }
        } else if let grid = node.gridLayout {
            let ordered = sortRbxChildren(node.children.filter(\.visible), sortOrder: grid.sortOrder)
            let cell = evalUDim2(grid.cellSize, parentSize: innerSize)
            let gap = evalUDim2(grid.cellPadding, parentSize: innerSize)
            let colCount = max(1, Int((innerSize.width + gap.width) / max(1, cell.width + gap.width)))
            let cols = Array(repeating: GridItem(.fixed(max(10, cell.width)), spacing: gap.width), count: colCount)

            LazyVGrid(columns: cols, alignment: .leading, spacing: gap.height) {
                ForEach(ordered) { child in
                    RobloxNodeView(
                        node: child,
                        parentSize: cell,
                        isManagedByLayout: true,
                        onEvent: onEvent
                    )
                    .frame(width: cell.width, height: cell.height)
                }
            }
            .padding(pad)
            .frame(maxWidth: .infinity, alignment: rbxAlignment(x: grid.hAlign, y: grid.vAlign))
        } else {
            ZStack(alignment: .topLeading) {
                ForEach(node.children) { child in
                    RobloxNodeView(
                        node: child,
                        parentSize: innerSize,
                        isManagedByLayout: false,
                        onEvent: onEvent
                    )
                }
            }
            .padding(pad)
            .frame(width: innerSize.width, height: innerSize.height, alignment: .topLeading)
        }
    }
}

private struct RbxTextBoxView: View {
    let node: RbxGuiNode
    let pad: EdgeInsets
    let onEvent: (Int32, String, String) -> Void

    @State private var draftText: String

    init(node: RbxGuiNode, pad: EdgeInsets, onEvent: @escaping (Int32, String, String) -> Void) {
        self.node = node
        self.pad = pad
        self.onEvent = onEvent
        _draftText = State(initialValue: node.text)
    }

    var body: some View {
        TextField(node.placeholderText, text: $draftText)
            .font(rbxFont(node.font, size: node.textSize))
            .foregroundStyle(rbxColor(node.textColor, transparency: node.textTransparency))
            .multilineTextAlignment(rbxTextAlignment(node.textXAlign))
            .autocorrectionDisabled()
            .textInputAutocapitalization(.never)
            .padding(pad)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: rbxAlignment(x: node.textXAlign, y: node.textYAlign))
            .onChange(of: node.text) {
                if draftText != node.text { draftText = node.text }
            }
            .onChange(of: draftText) {
                onEvent(node.id, "text_changed", draftText)
            }
            .onSubmit {
                onEvent(node.id, "focus_lost", draftText)
            }
    }
}
