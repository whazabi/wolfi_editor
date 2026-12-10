// Network check for the streaming viewport: sends video-sized datagrams over
// QUIC with certificates from a private authority on both sides.
//
//   quic_check server --certs <dir> [--port 47700] [--congestion bbr|cubic]
//   quic_check client --certs <dir> --host <address> [--port 47700] [--mbit 50] [--seconds 10]
//
// The client also tries connections that must be refused. Both ends use
// msquic with OpenSSL, on Windows too (see README.md).

// BBR is still marked as a preview in msquic.
#define QUIC_API_ENABLE_PREVIEW_FEATURES 1
#include <msquic.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr uint16_t kDefaultPort = 47700;
constexpr uint32_t kFramesPerSecond = 60;
constexpr uint16_t kMaxDatagramSize = 1200;
constexpr uint32_t kMaxMbit = 1000;
constexpr uint32_t kMaxSeconds = 600;
// The server skips a frame while this many are still waiting, as a live stream must: a late frame is useless.
constexpr uint32_t kMaxWaitingFrames = 2;
// Datagrams starting with this frame number are view states: the server returns them unchanged.
constexpr uint32_t kEchoFrame = 0xFFFFFFFFu;

// Sent as plain memory: every machine in question is little-endian x64.
struct Request {
  uint32_t mbit;
  uint32_t seconds;
};

struct Report {
  uint32_t frames;  // including skipped ones
  uint32_t skippedFrames;
  uint32_t packets;
};

struct PacketHeader {
  uint32_t frame;
  uint16_t index;
  uint16_t count;
  uint64_t sendMicros;
};

const QUIC_API_TABLE* _quic = nullptr;
HQUIC _registration = nullptr;

uint64_t _NowMicros()
{
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count());
}

const QUIC_BUFFER& _Alpn()
{
  static uint8_t name[] = "wolfi-check";
  static const QUIC_BUFFER buffer{sizeof(name) - 1, name};
  return buffer;
}

// ---------------------------------------------------------------------------
// Certificates
// ---------------------------------------------------------------------------

// The DER bytes of the first certificate in a PEM file; empty when there is none.
std::vector<uint8_t> _LoadCertificate(const std::string& path)
{
  std::ifstream file(path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  const std::string beginMarker = "-----BEGIN CERTIFICATE-----";
  const size_t begin = text.find(beginMarker);
  const size_t end = text.find("-----END CERTIFICATE-----");
  std::vector<uint8_t> der;
  if (begin == std::string::npos || end == std::string::npos) {
    return der;
  }
  const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint32_t bits = 0;
  int bitCount = 0;
  for (size_t i = begin + beginMarker.size(); i < end; ++i) {
    const size_t value = alphabet.find(text[i]);
    if (value == std::string::npos) {
      continue;
    }
    bits = (bits << 6) | static_cast<uint32_t>(value);
    bitCount += 6;
    if (bitCount >= 8) {
      bitCount -= 8;
      der.push_back(static_cast<uint8_t>(bits >> bitCount));
    }
  }
  return der;
}

// msquic checks that the peer's certificate was issued by our authority, but with OpenSSL it never
// compares the server's name. So each side also requires the exact certificate it expects.
bool _IsExpectedPeer(const QUIC_CONNECTION_EVENT& event, const std::vector<uint8_t>& expected)
{
  const auto* peer = static_cast<const QUIC_BUFFER*>(event.PEER_CERTIFICATE_RECEIVED.Certificate);
  return peer != nullptr && !expected.empty() && peer->Length == expected.size() &&
         std::memcmp(peer->Buffer, expected.data(), expected.size()) == 0;
}

// `identity` names the .crt/.key pair to present; empty presents none (clients only).
HQUIC _OpenConfiguration(const std::string& certs,
                         const std::string& identity,
                         bool isClient,
                         QUIC_CONGESTION_CONTROL_ALGORITHM congestion)
{
  QUIC_SETTINGS settings{};
  settings.IdleTimeoutMs = 10000;
  settings.IsSet.IdleTimeoutMs = 1;
  settings.DatagramReceiveEnabled = 1;
  settings.IsSet.DatagramReceiveEnabled = 1;
  settings.PeerBidiStreamCount = 1;
  settings.IsSet.PeerBidiStreamCount = 1;
  settings.CongestionControlAlgorithm = static_cast<uint16_t>(congestion);
  settings.IsSet.CongestionControlAlgorithm = 1;

  HQUIC configuration = nullptr;
  QUIC_STATUS status = _quic->ConfigurationOpen(
      _registration, &_Alpn(), 1, &settings, sizeof(settings), nullptr, &configuration);
  if (QUIC_FAILED(status)) {
    std::printf("FAIL: ConfigurationOpen returned 0x%x\n", static_cast<unsigned>(status));
    return nullptr;
  }

  const std::string authority = certs + "/ca.crt";
  const std::string certificate = certs + "/" + identity + ".crt";
  const std::string key = certs + "/" + identity + ".key";
  QUIC_CERTIFICATE_FILE files{key.c_str(), certificate.c_str()};
  QUIC_CREDENTIAL_CONFIG credentials{};
  credentials.Type = identity.empty() ? QUIC_CREDENTIAL_TYPE_NONE : QUIC_CREDENTIAL_TYPE_CERTIFICATE_FILE;
  credentials.CertificateFile = identity.empty() ? nullptr : &files;
  credentials.CaCertificateFile = authority.c_str();
  credentials.Flags = QUIC_CREDENTIAL_FLAG_SET_CA_CERTIFICATE_FILE |
                      QUIC_CREDENTIAL_FLAG_USE_TLS_BUILTIN_CERTIFICATE_VALIDATION |
                      QUIC_CREDENTIAL_FLAG_INDICATE_CERTIFICATE_RECEIVED |
                      QUIC_CREDENTIAL_FLAG_USE_PORTABLE_CERTIFICATES |
                      (isClient ? QUIC_CREDENTIAL_FLAG_CLIENT : QUIC_CREDENTIAL_FLAG_REQUIRE_CLIENT_AUTHENTICATION);
  status = _quic->ConfigurationLoadCredential(configuration, &credentials);
  if (QUIC_FAILED(status)) {
    std::printf("FAIL: cannot load the certificates in %s (0x%x)\n", certs.c_str(), static_cast<unsigned>(status));
    _quic->ConfigurationClose(configuration);
    return nullptr;
  }
  return configuration;
}

// ---------------------------------------------------------------------------
// Sending. msquic needs the buffer until the send has finished.
// ---------------------------------------------------------------------------

struct SendBuffer {
  explicit SendBuffer(size_t size) : bytes(size), quic{static_cast<uint32_t>(size), bytes.data()} {}
  std::vector<uint8_t> bytes;
  QUIC_BUFFER quic;
  // Counts the datagrams that have not left this machine yet. Optional.
  std::atomic<uint32_t>* waiting = nullptr;
};

bool _SendDatagram(HQUIC connection, std::unique_ptr<SendBuffer> buffer)
{
  SendBuffer* raw = buffer.get();
  std::atomic<uint32_t>* waiting = raw->waiting;
  if (waiting != nullptr) {
    ++*waiting;
  }
  if (QUIC_FAILED(_quic->DatagramSend(connection, &raw->quic, 1, QUIC_SEND_FLAG_NONE, raw))) {
    if (waiting != nullptr) {
      --*waiting;
    }
    return false;
  }
  buffer.release();
  return true;
}

void _HandleDatagramSendState(const QUIC_CONNECTION_EVENT& event)
{
  const QUIC_DATAGRAM_SEND_STATE state = event.DATAGRAM_SEND_STATE_CHANGED.State;
  auto* buffer = static_cast<SendBuffer*>(event.DATAGRAM_SEND_STATE_CHANGED.ClientContext);
  // The first report is either "sent" or "canceled".
  if (buffer->waiting != nullptr) {
    --*buffer->waiting;
    buffer->waiting = nullptr;
  }
  if (QUIC_DATAGRAM_SEND_STATE_IS_FINAL(state)) {
    delete buffer;
  }
}

template<typename Message> bool _SendMessage(HQUIC stream, const Message& message)
{
  auto buffer = std::make_unique<SendBuffer>(sizeof(message));
  std::memcpy(buffer->bytes.data(), &message, sizeof(message));
  SendBuffer* raw = buffer.get();
  if (QUIC_FAILED(_quic->StreamSend(stream, &raw->quic, 1, QUIC_SEND_FLAG_FIN, raw))) {
    return false;
  }
  buffer.release();
  return true;
}

void _AppendReceived(const QUIC_STREAM_EVENT& event, std::vector<uint8_t>& target)
{
  for (uint32_t i = 0; i < event.RECEIVE.BufferCount; ++i) {
    const QUIC_BUFFER& buffer = event.RECEIVE.Buffers[i];
    // No message is larger than this; drop the rest of a misbehaving peer.
    const size_t room = 64 - std::min<size_t>(target.size(), 64);
    target.insert(target.end(), buffer.Buffer, buffer.Buffer + std::min<size_t>(buffer.Length, room));
  }
}

// ---------------------------------------------------------------------------
// Server
// ---------------------------------------------------------------------------

struct Server;

struct Session {
  Server* server = nullptr;
  HQUIC connection = nullptr;
  HQUIC stream = nullptr;
  std::vector<uint8_t> received;
  std::thread sender;
  std::atomic<uint16_t> maxDatagram{0};
  std::atomic<uint32_t> waitingPackets{0};
  std::atomic<bool> stopping{false};
  std::atomic<bool> finished{false};
};

struct Server {
  HQUIC configuration = nullptr;
  std::vector<uint8_t> allowedClient;
  std::mutex mutex;
  std::condition_variable changed;
  std::list<std::unique_ptr<Session>> sessions;
};

void _SendVideo(Session* session, Request request)
{
  const uint32_t mbit = std::clamp(request.mbit, 1u, kMaxMbit);
  const uint32_t frameCount = std::clamp(request.seconds, 1u, kMaxSeconds) * kFramesPerSecond;
  const size_t frameBytes = static_cast<size_t>(mbit) * 1000 * 1000 / 8 / kFramesPerSecond;
  Report report{};
  const Clock::time_point start = Clock::now();
  for (uint32_t frame = 0; frame < frameCount && !session->stopping; ++frame) {
    std::this_thread::sleep_until(start + std::chrono::microseconds(uint64_t{frame} * 1000000 / kFramesPerSecond));
    const size_t packetSize = std::min<size_t>(session->maxDatagram, kMaxDatagramSize);
    if (packetSize <= sizeof(PacketHeader)) {
      continue;
    }
    const size_t packets = (frameBytes + packetSize - 1) / packetSize;
    ++report.frames;
    if (session->waitingPackets > packets * kMaxWaitingFrames) {
      ++report.skippedFrames;
      continue;
    }
    PacketHeader header{frame, 0, static_cast<uint16_t>(packets), _NowMicros()};
    for (; header.index < header.count; ++header.index) {
      auto buffer = std::make_unique<SendBuffer>(packetSize);
      std::memcpy(buffer->bytes.data(), &header, sizeof(header));
      buffer->waiting = &session->waitingPackets;
      if (_SendDatagram(session->connection, std::move(buffer))) {
        ++report.packets;
      }
    }
  }
  // Let the last datagrams arrive before the report ends the test.
  for (int i = 0; i < 10 && !session->stopping; ++i) {
    std::this_thread::sleep_for(50ms);
  }
  if (!session->stopping) {
    _SendMessage(session->stream, report);
    std::printf(
        "Sent %u of %u frames in %u packets\n", report.frames - report.skippedFrames, report.frames, report.packets);
  }
}

QUIC_STATUS QUIC_API _ServerStreamCallback(HQUIC, void* context, QUIC_STREAM_EVENT* event)
{
  auto* session = static_cast<Session*>(context);
  switch (event->Type) {
    case QUIC_STREAM_EVENT_RECEIVE:
      _AppendReceived(*event, session->received);
      break;
    case QUIC_STREAM_EVENT_PEER_SEND_SHUTDOWN:
      if (session->received.size() == sizeof(Request) && !session->sender.joinable()) {
        Request request;
        std::memcpy(&request, session->received.data(), sizeof(request));
        std::printf("Client requested %u Mbit/s for %u s\n", request.mbit, request.seconds);
        session->sender = std::thread(_SendVideo, session, request);
      }
      break;
    case QUIC_STREAM_EVENT_SEND_COMPLETE:
      delete static_cast<SendBuffer*>(event->SEND_COMPLETE.ClientContext);
      break;
    default:
      break;
  }
  return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API _ServerConnectionCallback(HQUIC connection, void* context, QUIC_CONNECTION_EVENT* event)
{
  auto* session = static_cast<Session*>(context);
  switch (event->Type) {
    case QUIC_CONNECTION_EVENT_PEER_CERTIFICATE_RECEIVED:
      if (!_IsExpectedPeer(*event, session->server->allowedClient)) {
        std::printf("Refused a client whose certificate is not on the list\n");
        return QUIC_STATUS_BAD_CERTIFICATE;
      }
      break;
    case QUIC_CONNECTION_EVENT_CONNECTED:
      std::printf("Client connected\n");
      break;
    case QUIC_CONNECTION_EVENT_PEER_STREAM_STARTED:
      if (session->stream != nullptr) {
        return QUIC_STATUS_NOT_SUPPORTED;
      }
      session->stream = event->PEER_STREAM_STARTED.Stream;
      _quic->SetCallbackHandler(session->stream, reinterpret_cast<void*>(_ServerStreamCallback), session);
      break;
    case QUIC_CONNECTION_EVENT_DATAGRAM_STATE_CHANGED:
      session->maxDatagram = event->DATAGRAM_STATE_CHANGED.SendEnabled ? event->DATAGRAM_STATE_CHANGED.MaxSendLength :
                                                                         uint16_t{0};
      break;
    case QUIC_CONNECTION_EVENT_DATAGRAM_RECEIVED: {
      const QUIC_BUFFER& received = *event->DATAGRAM_RECEIVED.Buffer;
      if (received.Length == sizeof(PacketHeader)) {
        auto buffer = std::make_unique<SendBuffer>(received.Length);
        std::memcpy(buffer->bytes.data(), received.Buffer, received.Length);
        _SendDatagram(connection, std::move(buffer));
      }
      break;
    }
    case QUIC_CONNECTION_EVENT_DATAGRAM_SEND_STATE_CHANGED:
      _HandleDatagramSendState(*event);
      break;
    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT:
      std::printf("Connection ended: status 0x%x, code 0x%llx\n",
                  static_cast<unsigned>(event->SHUTDOWN_INITIATED_BY_TRANSPORT.Status),
                  static_cast<unsigned long long>(event->SHUTDOWN_INITIATED_BY_TRANSPORT.ErrorCode));
      break;
    case QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE: {
      // The main thread cleans up: joining the sender here could block msquic's own thread.
      const std::lock_guard lock(session->server->mutex);
      session->stopping = true;
      session->finished = true;
      session->server->changed.notify_one();
      break;
    }
    default:
      break;
  }
  return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API _ListenerCallback(HQUIC, void* context, QUIC_LISTENER_EVENT* event)
{
  auto* server = static_cast<Server*>(context);
  if (event->Type != QUIC_LISTENER_EVENT_NEW_CONNECTION) {
    return QUIC_STATUS_SUCCESS;
  }
  // Listed before msquic may call back, so that the main thread always finds a finished session.
  // If msquic refuses the configuration it keeps the connection, and the entry just stays unused.
  Session* session = nullptr;
  {
    const std::lock_guard lock(server->mutex);
    session = server->sessions.emplace_back(std::make_unique<Session>()).get();
  }
  session->server = server;
  session->connection = event->NEW_CONNECTION.Connection;
  _quic->SetCallbackHandler(session->connection, reinterpret_cast<void*>(_ServerConnectionCallback), session);
  return _quic->ConnectionSetConfiguration(session->connection, server->configuration);
}

int _RunServer(const std::string& certs, uint16_t port, QUIC_CONGESTION_CONTROL_ALGORITHM congestion)
{
  Server server;
  server.allowedClient = _LoadCertificate(certs + "/client.crt");
  if (server.allowedClient.empty()) {
    std::printf("FAIL: no certificate in %s/client.crt\n", certs.c_str());
    return 1;
  }
  server.configuration = _OpenConfiguration(certs, "server", false, congestion);
  if (server.configuration == nullptr) {
    return 1;
  }
  HQUIC listener = nullptr;
  QUIC_ADDR address{};
  QuicAddrSetFamily(&address, QUIC_ADDRESS_FAMILY_UNSPEC);
  QuicAddrSetPort(&address, port);
  QUIC_STATUS status = _quic->ListenerOpen(_registration, _ListenerCallback, &server, &listener);
  if (QUIC_SUCCEEDED(status)) {
    status = _quic->ListenerStart(listener, &_Alpn(), 1, &address);
  }
  if (QUIC_FAILED(status)) {
    std::printf("FAIL: cannot listen on UDP port %u (0x%x)\n", port, static_cast<unsigned>(status));
    return 1;
  }
  std::printf("Listening on UDP port %u. Stop with Ctrl+C.\n", port);

  for (;;) {
    std::list<std::unique_ptr<Session>> finished;
    {
      std::unique_lock lock(server.mutex);
      server.changed.wait(lock, [&server] {
        return std::any_of(
            server.sessions.begin(), server.sessions.end(), [](const auto& s) { return s->finished.load(); });
      });
      for (auto it = server.sessions.begin(); it != server.sessions.end();) {
        const auto next = std::next(it);
        if ((*it)->finished) {
          finished.splice(finished.end(), server.sessions, it);
        }
        it = next;
      }
    }
    for (const std::unique_ptr<Session>& session : finished) {
      if (session->sender.joinable()) {
        session->sender.join();
      }
      if (session->stream != nullptr) {
        _quic->StreamClose(session->stream);
      }
      _quic->ConnectionClose(session->connection);
    }
  }
}

// ---------------------------------------------------------------------------
// Client
// ---------------------------------------------------------------------------

struct Client {
  std::vector<uint8_t> expectedServer;

  std::mutex mutex;
  std::condition_variable changed;
  bool connected = false;
  bool finished = false;
  bool datagramsEnabled = false;
  bool wrongServer = false;
  std::vector<uint8_t> reply;
  bool replyComplete = false;
  uint64_t transportError = 0;

  struct Frame {
    uint32_t received = 0;
    uint32_t expected = 0;
    int64_t delay = 0;  // newest arrival minus send time; the clocks differ by a constant
  };
  std::map<uint32_t, Frame> frames;
  uint64_t packets = 0;
  uint64_t bytes = 0;
  uint32_t highestFrame = 0;
  uint64_t outOfOrder = 0;
  std::vector<double> roundTrips;  // ms
};

void _ReceiveDatagram(Client& client, const QUIC_BUFFER& buffer)
{
  const uint64_t now = _NowMicros();
  if (buffer.Length < sizeof(PacketHeader)) {
    return;
  }
  PacketHeader header;
  std::memcpy(&header, buffer.Buffer, sizeof(header));
  const std::lock_guard lock(client.mutex);
  if (header.frame == kEchoFrame) {
    client.roundTrips.push_back((now - header.sendMicros) / 1000.0);
    return;
  }
  ++client.packets;
  client.bytes += buffer.Length;
  if (header.frame < client.highestFrame) {
    ++client.outOfOrder;
  }
  client.highestFrame = std::max(client.highestFrame, header.frame);
  Client::Frame& frame = client.frames[header.frame];
  ++frame.received;
  frame.expected = header.count;
  frame.delay = static_cast<int64_t>(now - header.sendMicros);
}

QUIC_STATUS QUIC_API _ClientStreamCallback(HQUIC, void* context, QUIC_STREAM_EVENT* event)
{
  auto* client = static_cast<Client*>(context);
  switch (event->Type) {
    case QUIC_STREAM_EVENT_RECEIVE: {
      const std::lock_guard lock(client->mutex);
      _AppendReceived(*event, client->reply);
      break;
    }
    case QUIC_STREAM_EVENT_PEER_SEND_SHUTDOWN: {
      const std::lock_guard lock(client->mutex);
      client->replyComplete = true;
      client->changed.notify_all();
      break;
    }
    case QUIC_STREAM_EVENT_SEND_COMPLETE:
      delete static_cast<SendBuffer*>(event->SEND_COMPLETE.ClientContext);
      break;
    default:
      break;
  }
  return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API _ClientConnectionCallback(HQUIC, void* context, QUIC_CONNECTION_EVENT* event)
{
  auto* client = static_cast<Client*>(context);
  switch (event->Type) {
    case QUIC_CONNECTION_EVENT_PEER_CERTIFICATE_RECEIVED:
      if (!_IsExpectedPeer(*event, client->expectedServer)) {
        const std::lock_guard lock(client->mutex);
        client->wrongServer = true;
        return QUIC_STATUS_BAD_CERTIFICATE;
      }
      break;
    case QUIC_CONNECTION_EVENT_DATAGRAM_RECEIVED:
      _ReceiveDatagram(*client, *event->DATAGRAM_RECEIVED.Buffer);
      break;
    case QUIC_CONNECTION_EVENT_DATAGRAM_SEND_STATE_CHANGED:
      _HandleDatagramSendState(*event);
      break;
    case QUIC_CONNECTION_EVENT_CONNECTED:
    case QUIC_CONNECTION_EVENT_DATAGRAM_STATE_CHANGED:
    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT:
    case QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE: {
      const std::lock_guard lock(client->mutex);
      if (event->Type == QUIC_CONNECTION_EVENT_CONNECTED) {
        client->connected = true;
      }
      else if (event->Type == QUIC_CONNECTION_EVENT_DATAGRAM_STATE_CHANGED) {
        client->datagramsEnabled = event->DATAGRAM_STATE_CHANGED.SendEnabled;
      }
      else if (event->Type == QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT) {
        client->transportError = event->SHUTDOWN_INITIATED_BY_TRANSPORT.ErrorCode;
      }
      else {
        client->finished = true;
      }
      client->changed.notify_all();
      break;
    }
    default:
      break;
  }
  return QUIC_STATUS_SUCCESS;
}

// Connects, requests video and waits for the report. The results stay in `client`.
bool _RunConnection(Client& client,
                    const std::string& certs,
                    const std::string& identity,
                    const std::string& host,
                    uint16_t port,
                    Request request,
                    QUIC_STATISTICS_V2* statistics)
{
  HQUIC configuration = _OpenConfiguration(certs, identity, true, QUIC_CONGESTION_CONTROL_ALGORITHM_CUBIC);
  if (configuration == nullptr) {
    return false;
  }
  HQUIC connection = nullptr;
  HQUIC stream = nullptr;
  bool started = QUIC_SUCCEEDED(
                     _quic->ConnectionOpen(_registration, _ClientConnectionCallback, &client, &connection)) &&
                 QUIC_SUCCEEDED(_quic->StreamOpen(
                     connection, QUIC_STREAM_OPEN_FLAG_NONE, _ClientStreamCallback, &client, &stream)) &&
                 QUIC_SUCCEEDED(_quic->StreamStart(stream, QUIC_STREAM_START_FLAG_NONE)) &&
                 _SendMessage(stream, request);
  if (started) {
    started = QUIC_SUCCEEDED(
        _quic->ConnectionStart(connection, configuration, QUIC_ADDRESS_FAMILY_UNSPEC, host.c_str(), port));
  }
  bool completed = false;
  if (started) {
    const Clock::time_point deadline = Clock::now() + std::chrono::seconds(request.seconds + 15);
    std::unique_lock lock(client.mutex);
    while (!client.finished && !client.replyComplete && Clock::now() < deadline) {
      // The editor will send its camera at this rate.
      client.changed.wait_for(lock, std::chrono::microseconds(1000000 / kFramesPerSecond));
      if (client.datagramsEnabled && !client.finished) {
        lock.unlock();
        auto buffer = std::make_unique<SendBuffer>(sizeof(PacketHeader));
        const PacketHeader header{kEchoFrame, 0, 0, _NowMicros()};
        std::memcpy(buffer->bytes.data(), &header, sizeof(header));
        _SendDatagram(connection, std::move(buffer));
        lock.lock();
      }
    }
    completed = client.replyComplete && client.reply.size() == sizeof(Report);
    lock.unlock();
    if (statistics != nullptr) {
      uint32_t size = sizeof(*statistics);
      _quic->GetParam(connection, QUIC_PARAM_CONN_STATISTICS_V2, &size, statistics);
    }
    _quic->ConnectionShutdown(connection, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE, 0);
    lock.lock();
    client.changed.wait_for(lock, 3s, [&client] { return client.finished; });
  }
  // Closing waits for callbacks that are still running.
  if (stream != nullptr) {
    _quic->StreamClose(stream);
  }
  if (connection != nullptr) {
    _quic->ConnectionClose(connection);
  }
  _quic->ConfigurationClose(configuration);
  return completed;
}

double _Percentile(std::vector<double>& values, double fraction)
{
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  return values[static_cast<size_t>(fraction * static_cast<double>(values.size() - 1))];
}

bool _CheckVideo(const std::string& certs, const std::string& host, uint16_t port, Request request)
{
  Client client;
  client.expectedServer = _LoadCertificate(certs + "/server.crt");
  QUIC_STATISTICS_V2 statistics{};
  if (!_RunConnection(client, certs, "client", host, port, request, &statistics)) {
    if (client.wrongServer) {
      std::printf("FAIL: the server's certificate is not the one in %s/server.crt\n", certs.c_str());
    }
    else if (client.connected) {
      std::printf("FAIL: connected, but the test did not finish (code 0x%llx)\n",
                  static_cast<unsigned long long>(client.transportError));
    }
    else {
      std::printf(
          "FAIL: no connection to %s, UDP port %u (code 0x%llx). Is the server running, is a firewall blocking "
          "it, and do both machines use the same certificates?\n",
          host.c_str(),
          port,
          static_cast<unsigned long long>(client.transportError));
    }
    return false;
  }

  Report report;
  std::memcpy(&report, client.reply.data(), sizeof(report));
  uint32_t completeFrames = 0;
  std::vector<double> delays;
  int64_t lowestDelay = INT64_MAX;
  for (const auto& [number, frame] : client.frames) {
    lowestDelay = std::min(lowestDelay, frame.delay);
  }
  for (const auto& [number, frame] : client.frames) {
    if (frame.received == frame.expected) {
      ++completeFrames;
      delays.push_back((frame.delay - lowestDelay) / 1000.0);
    }
  }
  if (report.frames == 0 || report.packets == 0) {
    std::printf("FAIL: the server could not send datagrams\n");
    return false;
  }
  const double loss = 100.0 * (1.0 - static_cast<double>(client.packets) / report.packets);
  const double complete = 100.0 * completeFrames / report.frames;
  const double jitter = _Percentile(delays, 0.95);
  const double roundTrip = _Percentile(client.roundTrips, 0.95);
  std::printf("  received         %.1f Mbit/s\n", client.bytes * 8.0 / 1e6 * kFramesPerSecond / report.frames);
  std::printf("  packets lost     %.3f %% of %u\n", loss, report.packets);
  std::printf("  frames skipped   %.2f %% (the server saw the network as full)\n",
              100.0 * report.skippedFrames / report.frames);
  std::printf("  complete frames  %.2f %% of %u\n", complete, report.frames);
  std::printf("  packets of an older frame after a newer one: %llu\n",
              static_cast<unsigned long long>(client.outOfOrder));
  std::printf("  frame delay over the fastest frame: median %.1f ms, 95%% below %.1f ms, worst %.1f ms\n",
              _Percentile(delays, 0.5),
              jitter,
              _Percentile(delays, 1.0));
  std::printf("  round trip under load: median %.1f ms, 95%% below %.1f ms (idle network: %.2f ms)\n",
              _Percentile(client.roundTrips, 0.5),
              roundTrip,
              statistics.MinRtt / 1000.0);
  // One frame at 60 fps lasts 16.7 ms. Losing 1% of the frames means a glitch about twice a second.
  const bool ok = complete >= 99.0 && jitter <= 16.7 && roundTrip <= 33.0;
  std::printf("%s video at %u Mbit/s (needs 99 %% complete frames, 16.7 ms delay, 33 ms round trip)\n",
              ok ? "PASS" : "FAIL",
              request.mbit);
  return ok;
}

// The server must not serve this identity.
bool _CheckRefused(const char* description,
                   const std::string& certs,
                   const std::string& identity,
                   const std::string& expectedServer,
                   const std::string& host,
                   uint16_t port)
{
  Client client;
  client.expectedServer = _LoadCertificate(certs + "/" + expectedServer + ".crt");
  const bool served = _RunConnection(client, certs, identity, host, port, Request{1, 1}, nullptr);
  // A timeout would look like a refusal, so require an explicit answer. TLS alerts are 0x100 to 0x1ff.
  const bool refused = !served && client.packets == 0 &&
                       (client.wrongServer || (client.transportError >= 0x100 && client.transportError <= 0x1ff));
  std::printf("%s %s (code 0x%llx)\n",
              refused ? "PASS refused:" : "FAIL not properly refused:",
              description,
              static_cast<unsigned long long>(client.transportError));
  return refused;
}

int _RunClient(const std::string& certs, const std::string& host, uint16_t port, Request request)
{
  std::printf("Video at %u Mbit/s for %u s from %s:\n", request.mbit, request.seconds, host.c_str());
  if (!_CheckVideo(certs, host, port, request)) {
    std::printf("FAIL\n");
    return 1;
  }
  bool ok = _CheckRefused("client without a certificate", certs, "", "server", host, port);
  ok &= _CheckRefused("client from another authority", certs, "foreign", "server", host, port);
  ok &= _CheckRefused("client of our authority, not on the list", certs, "unlisted", "server", host, port);
  ok &= _CheckRefused("server that is not the expected one", certs, "client", "unlisted", host, port);
  std::printf("%s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

int _Usage()
{
  std::printf(
      "quic_check server --certs <dir> [--port 47700] [--congestion bbr|cubic]\n"
      "quic_check client --certs <dir> --host <address> [--port 47700] [--mbit 50] [--seconds 10]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv)
{
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const std::string mode = argc > 1 ? argv[1] : "";
  std::string certs;
  std::string host;
  QUIC_CONGESTION_CONTROL_ALGORITHM congestion = QUIC_CONGESTION_CONTROL_ALGORITHM_BBR;
  long port = kDefaultPort;
  long mbit = 50;
  long seconds = 10;
  for (int i = 2; i < argc; i += 2) {
    const std::string option = argv[i];
    if (i + 1 >= argc) {
      return _Usage();
    }
    const char* value = argv[i + 1];
    if (option == "--certs") {
      certs = value;
    }
    else if (option == "--host") {
      host = value;
    }
    else if (option == "--congestion" && std::strcmp(value, "cubic") == 0) {
      congestion = QUIC_CONGESTION_CONTROL_ALGORITHM_CUBIC;
    }
    else if (option == "--congestion" && std::strcmp(value, "bbr") == 0) {
      congestion = QUIC_CONGESTION_CONTROL_ALGORITHM_BBR;
    }
    else if (option == "--port") {
      port = std::atol(value);
    }
    else if (option == "--mbit") {
      mbit = std::atol(value);
    }
    else if (option == "--seconds") {
      seconds = std::atol(value);
    }
    else {
      return _Usage();
    }
  }
  const bool isServer = mode == "server";
  if ((!isServer && mode != "client") || certs.empty() || (!isServer && host.empty()) || port < 1 || port > 65535 ||
      mbit < 1 || mbit > static_cast<long>(kMaxMbit) || seconds < 1 || seconds > static_cast<long>(kMaxSeconds))
  {
    return _Usage();
  }

  if (QUIC_FAILED(MsQuicOpen2(&_quic))) {
    std::printf("FAIL: cannot start msquic\n");
    return 1;
  }
  const QUIC_REGISTRATION_CONFIG registration{"wolfi-check", QUIC_EXECUTION_PROFILE_LOW_LATENCY};
  if (QUIC_FAILED(_quic->RegistrationOpen(&registration, &_registration))) {
    std::printf("FAIL: cannot register with msquic\n");
    return 1;
  }
  const int result = isServer ? _RunServer(certs, static_cast<uint16_t>(port), congestion) :
                                _RunClient(certs,
                                           host,
                                           static_cast<uint16_t>(port),
                                           Request{static_cast<uint32_t>(mbit), static_cast<uint32_t>(seconds)});
  _quic->RegistrationClose(_registration);
  MsQuicClose(_quic);
  return result;
}
