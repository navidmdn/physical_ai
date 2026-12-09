import Foundation
import Observation

/// What the car reports on GET /status (only the fields the app shows).
struct CarStatus: Decodable {
    let fw: String?
    let fps: Double?
    let rssi: Int?
    let update_mode: Bool?
    let duty_l: Int?
    let duty_r: Int?
}

/// WebSocket link to the car: sends "L R" (-100...100) motor commands.
/// The car stops by itself if no command arrives for 300 ms, so a dropped
/// link is always safe.
@Observable @MainActor
final class CarLink {
    var host: String = UserDefaults.standard.string(forKey: "carHost") ?? "192.168.4.1" {
        didSet { UserDefaults.standard.set(host, forKey: "carHost") }
    }
    private(set) var connected = false
    private(set) var status: CarStatus?

    private var socket: URLSessionWebSocketTask?
    private var wanted = false
    private var statusTask: Task<Void, Never>?
    private let session: URLSession = {
        let c = URLSessionConfiguration.default
        c.timeoutIntervalForRequest = 3
        c.waitsForConnectivity = false
        c.requestCachePolicy = .reloadIgnoringLocalCacheData
        return URLSession(configuration: c)
    }()

    func connect() {
        wanted = true
        if socket == nil { openSocket() }
        if statusTask == nil { statusTask = Task { await pollStatus() } }
    }

    func disconnect() {
        wanted = false
        socket?.cancel(with: .goingAway, reason: nil)
        socket = nil
        connected = false
        statusTask?.cancel()
        statusTask = nil
    }

    func reconnect() {
        disconnect()
        connect()
    }

    func send(_ left: Int, _ right: Int) {
        guard connected, let t = socket else { return }
        t.send(.string("\(left) \(right)")) { [weak self] error in
            guard error != nil else { return }
            Task { @MainActor in self?.dropped(t) }
        }
    }

    // MARK: - internals

    private func openSocket() {
        guard let url = URL(string: "ws://\(host)/ws") else { return }
        let t = session.webSocketTask(with: url)
        socket = t
        t.resume()
        listen(t)
        t.sendPing { [weak self] error in
            Task { @MainActor in
                guard let self, self.socket === t else { return }
                if error == nil { self.connected = true } else { self.dropped(t) }
            }
        }
    }

    /// The car never sends messages; a pending receive just tells us when the socket dies.
    private func listen(_ t: URLSessionWebSocketTask) {
        t.receive { [weak self] result in
            Task { @MainActor in
                guard let self, self.socket === t else { return }
                switch result {
                case .success: self.listen(t)
                case .failure: self.dropped(t)
                }
            }
        }
    }

    private func dropped(_ t: URLSessionWebSocketTask) {
        guard socket === t else { return }
        t.cancel(with: .goingAway, reason: nil)
        socket = nil
        connected = false
        Task {
            try? await Task.sleep(for: .seconds(1))
            if wanted && socket == nil { openSocket() }
        }
    }

    private func pollStatus() async {
        while !Task.isCancelled {
            if let url = URL(string: "http://\(host)/status"),
               let (data, _) = try? await session.data(from: url),
               let s = try? JSONDecoder().decode(CarStatus.self, from: data) {
                status = s
            } else {
                status = nil
            }
            try? await Task.sleep(for: .seconds(1))
        }
    }
}
