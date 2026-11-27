import CoreBluetooth
import Foundation

// ============================================================================
// WatchBLEManager.swift — BLE central, seamless reconnect
// ============================================================================
// Mirrors the Android WatchBleManager reconnect strategy:
//   • Phase 1 (0–2 min after disconnect): scan every 10 s
//   • Phase 2 (>2 min): scan every 30 s
//   • Uses retrieveConnectedPeripherals / retrievePeripherals to instantly
//     re-attach when macOS or HID already has an active link.
//   • State restoration key so CoreBluetooth reconnects across app relaunch.
//
// After connecting:
//   1. Discover services + characteristics
//   2. Subscribe to TX (media command notifications)
//   3. Write HELLO|mac on the RX characteristic (identifies as Mac companion)
//   4. Write MEDIA|... with current Now Playing info

// MARK: - UUIDs

private let kServiceUUID       = CBUUID(string: "4fafc201-1fb5-459e-8fcc-c5c9c331914b")
private let kRxCharUUID        = CBUUID(string: "beb5483e-36e1-4688-b7f5-ea07361b26a8")
private let kTxCharUUID        = CBUUID(string: "c0b8e722-1d54-47b2-859a-1dc4638794c4")
private let kHidServiceUUID    = CBUUID(string: "1812")
private let kDeviceName        = "Prabhav's Smartwatch"
private let kSavedWatchKey     = "SavedWatchUUIDString"

// MARK: - Reconnect timing

private let kPhase1Interval: TimeInterval = 10
private let kPhase1Duration: TimeInterval = 120
private let kPhase2Interval: TimeInterval = 30
private let kScanTimeout:    TimeInterval = 15
private let kSetupTimeout:   TimeInterval = 30

// MARK: - WatchProtocol (shared constants)

enum WatchProtocol {
    static let deviceName = kDeviceName
    static let CMD_PLAY_PAUSE:  UInt8 = 1
    static let CMD_NEXT_TRACK:  UInt8 = 2
    static let CMD_PREV_TRACK:  UInt8 = 8   // extension for Mac

    static func isWatch(identifier: UUID, name: String?, hasWatchService: Bool,
                        savedIdentifier: UUID?) -> Bool {
        return hasWatchService || name == kDeviceName || identifier == savedIdentifier
    }

    // Fit one complete message into both the negotiated write size and the
    // firmware's receive buffer. Reserve delimiters and playback state first.
    static func mediaMessage(artist: String, title: String, playing: Bool, maxBytes: Int) -> String? {
        let budget = min(240, maxBytes) - 9 // MEDIA| + two separators + state
        guard budget >= 0 else { return nil }
        func prefix(_ value: String, bytes: Int) -> String {
            var result = ""
            var used = 0
            for scalar in value.replacingOccurrences(of: "|", with: "/").unicodeScalars {
                let count = scalar.utf8.count
                if used + count > bytes { break }
                result.unicodeScalars.append(scalar)
                used += count
            }
            return result
        }
        let artist = prefix(artist, bytes: min(80, budget / 3))
        let title = prefix(title, bytes: budget - artist.utf8.count)
        return "MEDIA|\(artist)|\(title)|\(playing ? "1" : "0")"
    }
}

struct WatchInfo: Equatable {
    let build: String
    let capabilities: UInt16
    static func parse(_ text: String) -> WatchInfo? {
        let fields = text.split(separator: "|", omittingEmptySubsequences: false)
        guard fields.count == 4, fields[0] == "INFO", fields[1] == "2",
              fields[2].count == 8, fields[2].allSatisfy({ $0.isHexDigit }),
              let capabilities = UInt16(fields[3]) else { return nil }
        return WatchInfo(build: String(fields[2]).lowercased(), capabilities: capabilities)
    }
}

// A successful ATT write is necessary but does not prove role identification.
// Keep this state independent of CoreBluetooth for lifecycle regression tests.
struct WatchReadiness {
    private(set) var generation: UInt64 = 0
    private(set) var helloWritten = false
    private(set) var info: WatchInfo?
    var ready: Bool { helloWritten && info != nil }
    mutating func reset() { generation &+= 1; helloWritten = false; info = nil }
    mutating func wroteHello(generation: UInt64) {
        if generation == self.generation { helloWritten = true }
    }
    mutating func receivedInfo(_ info: WatchInfo, generation: UInt64) {
        if generation == self.generation { self.info = info }
    }
}

// MARK: - WatchBLEManager

final class WatchBLEManager: NSObject {

    static let shared = WatchBLEManager()

    // Callbacks (called on main thread)
    var onConnectionStateChanged: (() -> Void)?
    var onWatchCommand: ((UInt8) -> Void)?

    private(set) var isConnected = false {
        didSet { if isConnected != oldValue { onConnectionStateChanged?() } }
    }
    private(set) var isScanning = false {
        didSet { if isScanning != oldValue { onConnectionStateChanged?() } }
    }

    private var central: CBCentralManager!
    private var peripheral: CBPeripheral?
    private var watchService: CBService?
    private var rxChar: CBCharacteristic?
    private var txChar: CBCharacteristic?

    private var disconnectTime: Date?
    private var scanTimer: Timer?
    private var setupTimer: Timer?
    private var reconnectTimer: Timer?
    private var writeTimer: Timer?
    private var readiness = WatchReadiness()
    private(set) var statusText = "Not connected" {
        didSet { if statusText != oldValue { onConnectionStateChanged?() } }
    }
    var firmwareBuild: String? { readiness.info?.build }

    private var savedIdentifier: UUID? {
        UserDefaults.standard.string(forKey: kSavedWatchKey).flatMap(UUID.init(uuidString:))
    }

    private func matchesWatch(_ p: CBPeripheral, name: String? = nil, hasWatchService: Bool = false) -> Bool {
        WatchProtocol.isWatch(identifier: p.identifier, name: name ?? p.name,
                              hasWatchService: hasWatchService || (p.services?.contains { $0.uuid == kServiceUUID } ?? false),
                              savedIdentifier: savedIdentifier)
    }

    // Serialized write queue for GATT RX writes
    private var pendingWrites: [Data] = []
    private var inFlight: Data?
    private var inFlightGeneration: UInt64 = 0

    // MARK: - Public API

    func start() {
        // Runs on MainQueue (queue: nil) so timers & UI updates synchronize safely.
        central = CBCentralManager(
            delegate: self,
            queue: nil,
            options: [CBCentralManagerOptionRestoreIdentifierKey: "SmartWatchMacBLE"]
        )
    }

    /// Send a UTF-8 text message to the watch (writes to RX characteristic).
    func send(_ text: String) {
        NSLog("[BLE] Queued \(text.hasPrefix("MEDIA|") ? "media state" : "identification")")
        guard let data = text.data(using: .utf8) else { return }
        enqueueWrite(data)
    }

    /// Push the current Now Playing state to the watch.
    func sendMediaState() {
        guard isConnected, let peripheral = peripheral else { return }
        let info = MediaMonitor.shared.currentInfo
        guard let message = WatchProtocol.mediaMessage(artist: info.artist ?? "", title: info.title ?? "",
                playing: info.isPlaying, maxBytes: peripheral.maximumWriteValueLength(for: .withResponse)) else { return }
        send(message)
    }

    // MARK: - Write queue (main thread serialized)

    private func enqueueWrite(_ data: Data) {
        // Metadata is state, not an event stream: retain only its latest value.
        if data.starts(with: Data("MEDIA|".utf8)) {
            pendingWrites.removeAll { $0.starts(with: Data("MEDIA|".utf8)) }
        }
        guard pendingWrites.count < 4 else { failConnection("Write backlog exceeded"); return }
        pendingWrites.append(data)
        drainWrites()
    }

    private func drainWrites() {
        guard inFlight == nil,
              let peripheral = peripheral,
              peripheral.state == .connected,
              let rxChar = rxChar,
              !pendingWrites.isEmpty else { return }

        let data = pendingWrites.removeFirst()
        guard data.count <= peripheral.maximumWriteValueLength(for: .withResponse) else {
            failConnection("Watch write limit is too small")
            return
        }
        inFlight = data
        inFlightGeneration = readiness.generation
        let generation = readiness.generation
        writeTimer?.invalidate()
        writeTimer = Timer.scheduledTimer(withTimeInterval: data.starts(with: Data("HELLO|".utf8)) ? 20 : 5, repeats: false) { [weak self] _ in
            guard let self, self.readiness.generation == generation, self.inFlight != nil else { return }
            // Never reuse an ACK slot after timeout: reconnect before another write.
            self.failConnection("Watch write timed out; reconnecting")
        }
        peripheral.writeValue(data, for: rxChar, type: .withResponse)
    }

    // MARK: - Scan / connect

    private func startScan() {
        guard central.state == .poweredOn, !isConnected else { return }
        if isScanning { central.stopScan() }

        NSLog("[BLE] Starting BLE scan...")
        // Passing nil for services finds the watch even if service UUID is in scan response
        central.scanForPeripherals(withServices: nil, options: [
            CBCentralManagerScanOptionAllowDuplicatesKey: false
        ])
        isScanning = true
        statusText = "Scanning for watch"

        scanTimer?.invalidate()
        scanTimer = Timer.scheduledTimer(withTimeInterval: kScanTimeout, repeats: false) { [weak self] _ in
            self?.stopScan()
            self?.scheduleReconnect()
        }
    }

    private func stopScan() {
        scanTimer?.invalidate()
        scanTimer = nil
        if isScanning {
            central.stopScan()
            isScanning = false
        }
    }

    private func scheduleReconnect() {
        guard !isConnected, central.state == .poweredOn else { return }
        let elapsed = disconnectTime.map { Date().timeIntervalSince($0) } ?? 9999
        let delay = elapsed < kPhase1Duration ? kPhase1Interval : kPhase2Interval
        reconnectTimer?.invalidate()
        reconnectTimer = Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { [weak self] _ in
            self?.attemptReconnect()
        }
    }

    private func attemptReconnect() {
        guard !isConnected, central.state == .poweredOn else { return }
        if let p = peripheral, p.state == .connecting || p.state == .connected { return }

        // 1. If we already retain a peripheral, try connecting directly
        if let p = peripheral, p.state == .disconnected {
            NSLog("[BLE] Reconnecting existing peripheral...")
            connect(p)
            return
        }

        // 2. Fast check: is macOS already connected to the watch (e.g. HID profile)?
        let connectedList = central.retrieveConnectedPeripherals(withServices: [kServiceUUID, kHidServiceUUID])
        if let p = connectedList.first(where: { matchesWatch($0) }) {
            NSLog("[BLE] Found already-connected peripheral: \(p.identifier)")
            connect(p)
            return
        }

        // 3. Known peripheral restoration from UserDefaults
        if peripheral == nil,
           let savedUUIDStr = UserDefaults.standard.string(forKey: kSavedWatchKey),
           let savedUUID = UUID(uuidString: savedUUIDStr) {
            let known = central.retrievePeripherals(withIdentifiers: [savedUUID])
            if let p = known.first {
                NSLog("[BLE] Found known saved peripheral: \(p.identifier)")
                connect(p)
                return
            }
        }

        // 4. Also scan to find advertising watch
        startScan()
    }

    // MARK: - Setup after connection

    private func connect(_ p: CBPeripheral) {
        stopScan()
        reconnectTimer?.invalidate()
        peripheral = p
        statusText = "Connecting"
        central.connect(p, options: [CBConnectPeripheralOptionNotifyOnDisconnectionKey: true])
        armSetupTimeout(p)
    }

    private func armSetupTimeout(_ p: CBPeripheral) {
        setupTimer?.invalidate()
        setupTimer = Timer.scheduledTimer(withTimeInterval: kSetupTimeout, repeats: false) { [weak self] _ in
            guard let self, !self.isConnected, self.peripheral?.identifier == p.identifier else { return }
            NSLog("[BLE] Connect/setup timeout — dropping link")
            self.failConnection("Watch setup timed out; protocol v2 firmware and pairing required")
        }
    }

    private func onConnected(_ p: CBPeripheral) {
        peripheral = p
        peripheral?.delegate = self
        watchService = nil
        rxChar = nil
        txChar = nil
        writeTimer?.invalidate()
        inFlight = nil
        pendingWrites = []
        readiness.reset()
        statusText = "Discovering watch services"

        armSetupTimeout(p)
        p.discoverServices([kServiceUUID])
    }

    private func beginIdentification() {
        guard !readiness.helloWritten, inFlight == nil else { return }
        statusText = "Pairing and identifying watch"
        send("HELLO|mac|2")
    }

    private func finishIdentificationIfReady() {
        guard readiness.ready, !isConnected else { return }
        setupTimer?.invalidate()
        setupTimer = nil
        if let peripheral = peripheral {
            UserDefaults.standard.set(peripheral.identifier.uuidString, forKey: kSavedWatchKey)
        }
        isConnected = true
        statusText = "Connected to \(kDeviceName)"
        NSLog("[BLE] Protocol v2 identification confirmed")
        sendMediaState()
    }

    private func failConnection(_ reason: String) {
        statusText = reason
        writeTimer?.invalidate()
        inFlight = nil
        pendingWrites = []
        readiness.reset()
        isConnected = false
        if let p = peripheral { central.cancelPeripheralConnection(p) }
        else { scheduleReconnect() }
    }

    private func onDisconnected() {
        setupTimer?.invalidate()
        setupTimer = nil
        watchService = nil
        rxChar = nil
        txChar = nil
        writeTimer?.invalidate()
        writeTimer = nil
        inFlight = nil
        pendingWrites = []
        readiness.reset()
        let wasConnected = isConnected
        isConnected = false
        if wasConnected { disconnectTime = Date() }
        if !statusText.contains("timed out") { statusText = "Disconnected — reconnecting" }
        scheduleReconnect()
    }
}

// MARK: - CBCentralManagerDelegate

extension WatchBLEManager: CBCentralManagerDelegate {

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        NSLog("[BLE] Central state: \(central.state.rawValue)")
        if central.state == .poweredOn {
            disconnectTime = Date()
            attemptReconnect()
        } else {
            stopScan()
            reconnectTimer?.invalidate()
            peripheral = nil
            onDisconnected()
            statusText = central.state == .unauthorized ? "Bluetooth permission required" : "Bluetooth unavailable"
        }
    }

    func centralManager(_ central: CBCentralManager,
                        didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any],
                        rssi RSSI: NSNumber) {
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String
                ?? peripheral.name ?? ""
        let serviceUUIDs = advertisementData[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID] ?? []

        guard matchesWatch(peripheral, name: name, hasWatchService: serviceUUIDs.contains(kServiceUUID)) else { return }
        guard self.peripheral?.state != .connecting, self.peripheral?.state != .connected else { return }

        NSLog("[BLE] Found watch: '\(name)' (\(peripheral.identifier)) RSSI: \(RSSI)")
        connect(peripheral)
    }

    func centralManager(_ central: CBCentralManager,
                        didConnect peripheral: CBPeripheral) {
        guard peripheral === self.peripheral else { return }
        NSLog("[BLE] Connected to \(peripheral.name ?? peripheral.identifier.uuidString)")
        onConnected(peripheral)
    }

    func centralManager(_ central: CBCentralManager,
                        didFailToConnect peripheral: CBPeripheral,
                        error: Error?) {
        guard peripheral === self.peripheral else { return }
        NSLog("[BLE] Failed to connect: \(error?.localizedDescription ?? "unknown")")
        onDisconnected()
    }

    func centralManager(_ central: CBCentralManager,
                        didDisconnectPeripheral peripheral: CBPeripheral,
                        error: Error?) {
        guard peripheral === self.peripheral else { return }
        NSLog("[BLE] Disconnected: \(error?.localizedDescription ?? "clean")")
        onDisconnected()
    }

    func centralManager(_ central: CBCentralManager,
                        willRestoreState dict: [String: Any]) {
        if let peripherals = dict[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral],
           let p = peripherals.first(where: { matchesWatch($0) }) {
            self.peripheral = p
            p.delegate = self
            NSLog("[BLE] Restored peripheral \(p.identifier), state \(p.state.rawValue)")
            if p.state == .connected {
                onConnected(p)
            } else if p.state == .connecting {
                armSetupTimeout(p)
            }
        }
    }
}

// MARK: - CBPeripheralDelegate

extension WatchBLEManager: CBPeripheralDelegate {

    func peripheral(_ peripheral: CBPeripheral,
                    didDiscoverServices error: Error?) {
        guard peripheral === self.peripheral else { return }
        guard error == nil else {
            NSLog("[BLE] discoverServices error: \(error!.localizedDescription)")
            central.cancelPeripheralConnection(peripheral)
            return
        }
        guard let service = peripheral.services?.first(where: { $0.uuid == kServiceUUID }) else {
            NSLog("[BLE] Service not found")
            // Discard an identifier saved by older builds before service validation.
            if savedIdentifier == peripheral.identifier { UserDefaults.standard.removeObject(forKey: kSavedWatchKey) }
            central.cancelPeripheralConnection(peripheral)
            self.peripheral = nil
            onDisconnected()
            return
        }
        watchService = service
        peripheral.discoverCharacteristics([kRxCharUUID, kTxCharUUID], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral,
                    didDiscoverCharacteristicsFor service: CBService,
                    error: Error?) {
        guard peripheral === self.peripheral, service === watchService else { return }
        guard error == nil else {
            NSLog("[BLE] discoverCharacteristics error: \(error!.localizedDescription)")
            central.cancelPeripheralConnection(peripheral)
            return
        }
        for char in service.characteristics ?? [] {
            if char.uuid == kRxCharUUID  { rxChar = char }
            if char.uuid == kTxCharUUID  { txChar = char }
        }
        guard rxChar != nil, let txChar = txChar else {
            NSLog("[BLE] Required characteristics not found")
            central.cancelPeripheralConnection(peripheral)
            return
        }
        // Subscribe to TX (watch → Mac notifications)
        peripheral.setNotifyValue(true, for: txChar)
    }

    func peripheral(_ peripheral: CBPeripheral,
                    didUpdateNotificationStateFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral else { return }
        guard characteristic === txChar else { return }
        if let error = error {
            NSLog("[BLE] Notify subscription error: \(error.localizedDescription)")
            central.cancelPeripheralConnection(peripheral)
            return
        }
        if characteristic.uuid == kTxCharUUID && characteristic.isNotifying {
            NSLog("[BLE] Subscribed to TX — identifying watch")
            beginIdentification()
        }
    }

    func peripheral(_ peripheral: CBPeripheral,
                    didUpdateValueFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral, characteristic === txChar else { return }
        guard error == nil, let data = characteristic.value, !data.isEmpty else { return }
        if let text = String(data: data, encoding: .utf8), text.hasPrefix("INFO|") {
            guard let info = WatchInfo.parse(text), info.capabilities & 8 != 0 else {
                failConnection("Unsupported watch protocol/capabilities")
                return
            }
            readiness.receivedInfo(info, generation: readiness.generation)
            finishIdentificationIfReady()
            return
        }
        guard isConnected, data.count == 1 else { return }
        let cmd = data[0]
        if [WatchProtocol.CMD_PLAY_PAUSE, WatchProtocol.CMD_NEXT_TRACK, WatchProtocol.CMD_PREV_TRACK].contains(cmd) {
            onWatchCommand?(cmd)
        }
    }

    func peripheral(_ peripheral: CBPeripheral,
                    didWriteValueFor characteristic: CBCharacteristic,
                    error: Error?) {
        guard peripheral === self.peripheral, characteristic === rxChar else { return }
        guard let sent = inFlight, inFlightGeneration == readiness.generation else { return }
        writeTimer?.invalidate()
        writeTimer = nil
        inFlight = nil
        if error != nil {
            failConnection("Watch write rejected; check pairing")
            return
        }
        if sent == Data("HELLO|mac|2".utf8) {
            readiness.wroteHello(generation: inFlightGeneration)
            finishIdentificationIfReady()
        }
        drainWrites()
    }
}
