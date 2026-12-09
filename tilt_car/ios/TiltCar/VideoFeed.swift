import UIKit
import Observation

/// Shows the car's MJPEG stream (http://<car>:81/stream).
@Observable @MainActor
final class VideoFeed {
    private(set) var image: UIImage?
    private(set) var fps = 0.0

    private var stream: MJPEGStream?
    private var host = ""
    private var wanted = false
    private var frames = 0
    private var windowStart = Date()

    func start(host: String) {
        if wanted && host == self.host && stream != nil { return }
        self.host = host
        wanted = true
        open()
    }

    func stop() {
        wanted = false
        stream?.stop()
        stream = nil
        fps = 0
    }

    private func open() {
        stream?.stop()
        guard let url = URL(string: "http://\(host):81/stream") else { return }
        let s = MJPEGStream()
        s.onFrame = { [weak self] img in
            Task { @MainActor in self?.show(img) }
        }
        s.onEnd = { [weak self, weak s] in
            Task { @MainActor in
                try? await Task.sleep(for: .seconds(1))
                guard let self, self.wanted, let s, self.stream === s else { return }
                self.open()                               // reconnect
            }
        }
        stream = s
        s.start(url: url)
    }

    private func show(_ img: UIImage) {
        image = img
        frames += 1
        let dt = Date().timeIntervalSince(windowStart)
        if dt >= 1 {
            fps = Double(frames) / dt
            frames = 0
            windowStart = Date()
        }
    }
}

/// Minimal MJPEG reader: pulls complete JPEGs (FFD8 ... FFD9) out of the byte
/// stream and hands over only the newest one (no backlog = no growing lag).
final class MJPEGStream: NSObject, URLSessionDataDelegate {
    var onFrame: ((UIImage) -> Void)?
    var onEnd: (() -> Void)?

    private var session: URLSession?
    private var buffer = Data()
    private let soi = Data([0xFF, 0xD8])
    private let eoi = Data([0xFF, 0xD9])

    func start(url: URL) {
        let cfg = URLSessionConfiguration.default
        cfg.requestCachePolicy = .reloadIgnoringLocalCacheData
        cfg.timeoutIntervalForRequest = 5                 // no data for 5 s -> reconnect
        let q = OperationQueue()
        q.maxConcurrentOperationCount = 1
        session = URLSession(configuration: cfg, delegate: self, delegateQueue: q)
        session?.dataTask(with: url).resume()
    }

    func stop() {
        onEnd = nil
        onFrame = nil
        session?.invalidateAndCancel()
        session = nil
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        buffer.append(data)
        var newest: Data?
        while let s = buffer.range(of: soi),
              let e = buffer.range(of: eoi, options: [], in: s.upperBound..<buffer.endIndex) {
            newest = buffer.subdata(in: s.lowerBound..<e.upperBound)
            buffer.removeSubrange(buffer.startIndex..<e.upperBound)
        }
        if buffer.count > 1_000_000 { buffer.removeAll() }   // garbage guard
        if let jpeg = newest, let img = UIImage(data: jpeg)?.preparingForDisplay() {
            onFrame?(img)
        }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        onEnd?()
    }
}
