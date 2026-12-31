import CoreImage
import Foundation
import ImageIO
import UniformTypeIdentifiers
import Vision

struct Request: Decodable {
  let task, mode, raw, work: String
  let base, plate, mask, ai: String?
  let highlights: String?
  let roi: [Int]?
  let fixes, repairs: [[Float]]?
  let backgroundOnlyPass: Bool?
  let boxes: [Float]?
  let ev, strength: Float
}

struct Failure: LocalizedError {
  let message: String
  init(_ text: String) { message = text }
  var errorDescription: String? { message }
}
let ctx = CIContext(options: [.cacheIntermediates: false])
let space = CGColorSpace(name: CGColorSpace.sRGB)!
func url(_ path: String) -> URL { URL(fileURLWithPath: path) }
func normalize(_ im: CIImage) -> CIImage {
  im.transformed(by: CGAffineTransform(translationX: -im.extent.minX, y: -im.extent.minY))
}
func load(_ path: String) throws -> CIImage {
  guard let im = CIImage(contentsOf: url(path), options: [.applyOrientationProperty: true]),
    im.extent.width >= 32, im.extent.height >= 32
  else { throw Failure("无法解码图像 \(path)") }
  return normalize(im)
}
func scale(_ im: CIImage, _ w: Int, _ h: Int) -> CIImage {
  let rect = CGRect(x: 0, y: 0, width: w, height: h)
  let sx = CGFloat(w) / im.extent.width
  let sy = CGFloat(h) / im.extent.height
  return im.clampedToExtent().transformed(by: CGAffineTransform(scaleX: sx, y: sy)).cropped(
    to: rect)
}
func thumbnail(_ im: CIImage, _ maxSide: CGFloat) -> CIImage {
  let s = min(1, maxSide / max(im.extent.width, im.extent.height))
  let rect = CGRect(
    x: 0, y: 0, width: round(im.extent.width * s), height: round(im.extent.height * s))
  return im.clampedToExtent().applyingFilter(
    "CILanczosScaleTransform", parameters: [kCIInputScaleKey: s, kCIInputAspectRatioKey: 1]
  ).cropped(to: rect)
}
func rgba(_ im: CIImage) -> [UInt8] {
  let row = Int(im.extent.width) * 4
  var result = [UInt8](repeating: 0, count: row * Int(im.extent.height))
  ctx.render(
    im, toBitmap: &result, rowBytes: row, bounds: im.extent, format: .RGBA8, colorSpace: space)
  return result
}
func image(_ bytes: [UInt8], _ w: Int, _ h: Int) -> CIImage {
  CIImage(
    bitmapData: Data(bytes), bytesPerRow: w * 4, size: CGSize(width: w, height: h), format: .RGBA8,
    colorSpace: space)
}
func cg(_ im: CIImage) throws -> CGImage {
  guard let output = ctx.createCGImage(im, from: im.extent, format: .RGBA8, colorSpace: space)
  else { throw Failure("无法生成原尺寸位图") }
  return output
}
func write(_ im: CIImage, _ path: String, _ quality: CGFloat = 0.99) throws {
  let jpg = path.hasSuffix(".jpg")
  guard
    let dest = CGImageDestinationCreateWithURL(
      url(path) as CFURL, (jpg ? UTType.jpeg : UTType.png).identifier as CFString, 1, nil)
  else { throw Failure("无法创建输出文件") }
  CGImageDestinationAddImage(
    dest, try cg(im), [kCGImageDestinationLossyCompressionQuality: quality] as CFDictionary)
  guard CGImageDestinationFinalize(dest) else { throw Failure("图像写入失败") }
}
func roiRect(_ b: [Int], _ w: Int, _ h: Int) throws -> CGRect {
  guard b.count == 4, b.allSatisfy({ $0 >= 0 && $0 <= max(w, h) }), b[2] > 24, b[3] > 24,
    b[0] + b[2] <= w, b[1] + b[3] <= h
  else { throw Failure("人脸框超出原图") }
  return CGRect(x: b[0], y: h - b[1] - b[3], width: b[2], height: b[3])
}
func landmarks(_ im: CIImage, _ w: Int, _ h: Int, _ box: [Int]?) throws -> [Float] {
  let rect = try box.map { try roiRect($0, w, h) } ?? im.extent
  let scan = try cg(thumbnail(normalize(im.cropped(to: rect)), 2304))
  let req = VNDetectFaceLandmarksRequest()
  try VNImageRequestHandler(cgImage: scan, options: [:]).perform([req])
  guard let faces = req.results, faces.count == 1, let lm = faces.first?.landmarks else {
    return []
  }
  var out = [Float]()
  for part in [lm.leftEye, lm.rightEye, lm.outerLips, lm.nose, lm.leftEyebrow, lm.rightEyebrow] {
    guard let points = part?.pointsInImage(imageSize: rect.size), points.count >= 2 else {
      return []
    }
    let xs = points.map { Float(rect.minX + $0.x) }
    let ys = points.map { Float(CGFloat(h) - rect.minY - $0.y) }
    out += [xs.min()!, ys.min()!, xs.max()!, ys.max()!]
  }
  if out[0] > out[4] {
    for i in 0..<4 {
      out.swapAt(i, i + 4)
      out.swapAt(16 + i, 20 + i)
    }
  }
  return out
}
func mask(_ im: CIImage, _ path: String) throws {
  let req = VNGenerateForegroundInstanceMaskRequest()
  let handler = VNImageRequestHandler(cgImage: try cg(im), options: [:])
  try handler.perform([req])
  guard let subject = req.results?.first, !subject.allInstances.isEmpty else {
    throw Failure("未检测到前景，请提供蒙版")
  }
  let map = try subject.generateScaledMaskForImage(
    forInstances: subject.allInstances, from: handler)
  let gray = CIImage(cvPixelBuffer: map, options: [.colorSpace: NSNull()])
  try write(gray, path)
}
func matchRatio(_ im: CIImage, _ w: Int, _ h: Int, _ tolerance: Double = 0.005) throws {
  if abs(Double(im.extent.width / im.extent.height) * Double(h) / Double(w) - 1) > tolerance {
    throw Failure("图像比例不匹配，请检查方向和裁切")
  }
}
func background(
  _ pixels: inout [UInt8], _ q: Request, _ w: Int, _ h: Int, _ boxes: [Float],
  _ result: inout [String: Any]
) throws {
  guard let plate = q.plate else { throw Failure("缺少该帧单独生成的背景") }
  let gen = try load(plate)
  try matchRatio(gen, w, h, 0.025)
  let light = thumbnail(gen, 2048)
  let pw = Int(light.extent.width)
  let ph = Int(light.extent.height)
  guard min(pw, ph) >= 400 else { throw Failure("生成图分辨率过低") }
  let guide = rgba(light)
  var data = guide
  let ratio = bp_plate(&data, Int32(pw), Int32(ph))
  guard ratio >= 0.08 else { throw Failure("生成图缺少足够的中性白棚区域") }
  let neutral = image(data, pw, ph).clampedToExtent().applyingGaussianBlur(
    sigma: max(pw, ph) > 1200 ? 9 : 6
  ).cropped(to: light.extent)
  let matte = try load(q.mask ?? q.work + "/mask.png")
  try matchRatio(matte, w, h)
  var m = rgba(scale(matte, w, h))
  let bg = rgba(scale(neutral, w, h))
  let changes = q.fixes ?? [], zones = q.repairs ?? []
  guard (changes + zones).allSatisfy({
    $0.count == 6 && $0.allSatisfy({ $0 >= 0 && $0 <= 1 }) && $0[4] > 0 && $0[4] <= 0.25
      && ($0[5] == 0 || $0[5] == 1)
  }), zones.allSatisfy({ $0[0] < $0[2] && $0[1] < $0[3] }) else {
    throw Failure("修补坐标格式有误")
  }
  let lightOnly = q.backgroundOnlyPass == true
  var metrics = [Float](repeating: 0, count: 4)
  let grade: Int32 = q.mode != "full" ? 0 :
    (q.highlights == "standard" ? 2 : (q.highlights == "protect" ? 3 : 1))
  let frac = bp_blend(
    &pixels, &m, bg, lightOnly ? nil : guide,
    Int32(pw), Int32(ph), Int32(w), Int32(h), q.mask == nil ? 1 : 0, grade,
    boxes.isEmpty ? nil : boxes, changes.flatMap { $0 }, Int32(changes.count),
    zones.flatMap { $0 }, Int32(zones.count), &metrics)
  guard frac != -4 else { throw Failure("原片白棚样本不足，请检查显影、保护蒙版和局部修补范围") }
  guard frac != -3 else { throw Failure("生成图缺少对应的人物轮廓，请核实编号并重新编辑当张照片") }
  guard frac > 0 else { throw Failure("蒙版覆盖异常或眼唇未受保护，请检查白前景、黑背景的蒙版") }
  let maps = image(m, w, h)
  func exportMap(_ name: String, _ channel: CIVector) throws {
    let gray = maps.applyingFilter("CIColorMatrix", parameters: [
      "inputRVector": channel, "inputGVector": channel, "inputBVector": channel,
    ])
    try write(thumbnail(gray, 2400), q.work + "/render/" + name)
  }
  try exportMap("matte.png", CIVector(x: 1, y: 0, z: 0, w: 0))
  try exportMap("repair.png", CIVector(x: 0, y: 1, z: 0, w: 0))
  result["profile"] = grade == 0 ? "background-only" : "natural-v4"
  if grade != 0 { result["highlights"] = q.highlights ?? "auto" }
  result["backgroundOnlyPass"] = lightOnly
  result["repairedPixels"] = Int(metrics[0])
  result["protectedOverlap"] = Int(metrics[1])
  result["highlightRisk"] = Int(metrics[2])
  result["darkBorder"] = Int(metrics[3])
  result["whiteSamples"] = ratio
  result["foreground"] = frac
}
func detail(
  _ pixels: inout [UInt8], _ q: Request, _ raw: CIImage, _ w: Int, _ h: Int, _ b: [Float],
  _ result: inout [String: Any]
) throws {
  let ax = (b[0] + b[2]) / 2
  let ay = (b[1] + b[3]) / 2
  let bx = (b[4] + b[6]) / 2
  let by = (b[5] + b[7]) / 2
  let s = min(2048, min(w, h), max(960, Int(hypotf(bx - ax, by - ay) * 4.7)))
  let x = max(0, min(w - s, Int((ax + bx) / 2) - s / 2))
  let y = max(0, min(h - s, Int((ay + by) / 2) - s * 2 / 5))
  let local = b.enumerated().map { $0.element - Float($0.offset % 2 == 0 ? x : y) }
  var crop = [UInt8](repeating: 0, count: s * s * 4)
  var linear = [UInt16](repeating: 0, count: s * s * 4)
  let region = CGRect(x: x, y: h - y - s, width: s, height: s)
  ctx.render(
    raw, toBitmap: &linear, rowBytes: s * 8, bounds: region, format: .RGBA16, colorSpace: space)
  for j in 0..<s {
    let k = ((j + y) * w + x) * 4
    crop[j * s * 4..<(j + 1) * s * 4] = pixels[k..<k + s * 4]
  }
  var metrics = [Float](repeating: 0, count: 3)
  var ai: [UInt8]? = nil
  if let path = q.ai {
    let alt = try load(path)
    try matchRatio(alt, 570, 530, 0.025)
    guard alt.extent.width >= 570 else { throw Failure("补偿图小于原始裁片") }
    ai = rgba(scale(alt, 570, 530))
  }
  let changed = bp_detail(&crop, linear, Int32(s), local, q.strength, ai, &metrics)
  guard changed > 0 else {
    if changed == -6 { throw Failure("RAW 与底片的眼部纹理未对齐，检查同名配对、方向或裁切") }
    if changed == -7 { throw Failure("补偿图对齐不可靠，请重新生成该图的脸部裁片") }
    throw Failure("未能安全增强眼部，核对人脸框和清晰度，代码 \(changed)")
  }
  for j in 0..<s {
    let k = ((j + y) * w + x) * 4
    pixels[k..<k + s * 4] = crop[j * s * 4..<(j + 1) * s * 4]
  }
  result["changed"] = Int(changed)
  result["sigma"] = Array(metrics[0...1])
  result["heavy"] = metrics[2] > 0
}
func run(_ q: Request) throws -> [String: Any] {
  guard let dev = CIRAWFilter(imageURL: url(q.raw)) else { throw Failure("本机无法解码这张 RAW") }
  dev.isDraftModeEnabled = false
  dev.scaleFactor = 1
  dev.exposure = q.ev
  guard let original = dev.outputImage else { throw Failure("RAW 显影失败") }
  let source = normalize(original)
  let w = Int(source.extent.width)
  let h = Int(source.extent.height)
  guard min(w, h) >= 640, max(w, h) <= 32000, w * h <= 150_000_000 else {
    throw Failure("请人工检查这张 RAW 的尺寸")
  }
  let base = try q.base.map { try load($0) } ?? source
  guard base.extent.size == source.extent.size else { throw Failure("已有成片的方向或尺寸与 RAW 不同") }
  var info: [String: Any] = ["width": w, "height": h]
  let doBG = q.mode == "full" || q.mode == "background"
  let doFace = q.mode == "full" || q.mode == "face"
  if q.task == "prepare" {
    let proof = thumbnail(base, 1920)
    info["previewWidth"] = Int(proof.extent.width)
    info["previewHeight"] = Int(proof.extent.height)
    try write(proof, q.work + "/preview.jpg", 0.94)
    let boxes = try landmarks(base, w, h, q.roi)
    info["boxes"] = boxes
    if doBG {
      do {
        try mask(proof, q.work + "/mask.png")
        info["autoMask"] = true
      } catch {
        info["autoMask"] = false
        info["warning"] = error.localizedDescription
      }
    }
    return info
  }
  let b = q.boxes ?? []
  guard b.count == 24 || (!doFace && b.isEmpty) else { throw Failure("需要标出原图中的人脸框后重新检测") }
  var pixels = rgba(base)
  let out = q.work + "/render/"
  var comparison: CGRect?
  if !b.isEmpty {
    let mx = Int((b[0] + b[2] + b[4] + b[6]) / 4)
    let my = Int((b[1] + b[3] + b[5] + b[7]) / 4)
    let x = max(0, min(mx - 285, w - 570))
    let y = max(0, min(my - 155, h - 530))
    comparison = CGRect(x: x, y: h - y - 530, width: 570, height: 530)
    try write(normalize(base.cropped(to: comparison!)), out + "before.png")
  }
  if doFace {
    dev.luminanceNoiseReductionAmount = 0.035
    dev.colorNoiseReductionAmount = 0.45
    dev.sharpnessAmount = 0.04
    dev.detailAmount = 0.38
    dev.moireReductionAmount = 0.10
    dev.contrastAmount = 0.02
    guard let clean = dev.outputImage, clean.extent.size == source.extent.size else {
      throw Failure("低锐化 RAW 几何不一致")
    }
    try detail(&pixels, q, normalize(clean), w, h, b, &info)
  }
  // Align eye detail against the untouched development before grading the scene.
  if doBG { try background(&pixels, q, w, h, b, &info) }
  try write(image(pixels, w, h), out + "full.jpg")
  let decoded = try load(out + "full.jpg")
  guard decoded.extent.size == source.extent.size else { throw Failure("导出尺寸异常") }
  if let box = comparison { try write(normalize(decoded.cropped(to: box)), out + "after.png") }
  try write(thumbnail(decoded, 1440), out + "proof.jpg", 0.94)
  return info
}
do {
  let req = try JSONDecoder().decode(
    Request.self, from: FileHandle.standardInput.readDataToEndOfFile())
  let report = try run(req)
  FileHandle.standardOutput.write(
    try JSONSerialization.data(withJSONObject: report, options: [.sortedKeys]))
} catch {
  FileHandle.standardError.write(Data((error.localizedDescription + "\n").utf8))
  exit(1)
}
