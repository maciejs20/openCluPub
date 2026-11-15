// esp-mqtt client of the MQTT plugin (mqtt_client.h): configuration from the plugin settings, the event
// handler that only queues, and the calls the cluio task makes.
//
// Thread safety: s_client and s_queue are created and destroyed by the cluio task only; the handler
// (client task) runs only between start() and stop(), and reads s_queue, which is created before the client and
// deleted after it (Z-742: nothing of a session stays allocated after stop()).
// s_connected and s_dropped are std::atomic (written by the handler, read by cluio and HTTP handlers).

#include "plugins/mqtt/mqtt_client.h"

#include <esp_crt_bundle.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_tls_errors.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <mbedtls/platform.h>
#include <mbedtls/ssl.h>
#include <mqtt_client.h>

#include <atomic>
#include <cerrno>
#include <cstring>

#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/sockets.h"
#include "mqtt_text.h"
#include "settings_model.h"

namespace plugins::mqtt
{
namespace
{

constexpr const char *kTag = "mqtt";

// The esp-mqtt buffers of the board hold the longest frames of the plugin (Z-742): a received PUBLISH of the longest
// topic and payload, and the longest CONNECT (client id, last will topic and "offline", user, password) or PUBLISH
// sent (output channel payload).  A larger frame would be split by the client into several events (counted as
// Oversize) or sent in parts.
static_assert(static_cast<std::size_t>(cfg::kMqttInBufferBytes) >=
                  mqtt_model::publish_frame_max(cfg::kMqttTopicMax, cfg::kMqttPayloadMax),
              "mqtt_in_buffer_bytes below the longest received frame");
static_assert(static_cast<std::size_t>(cfg::kMqttOutBufferBytes) >=
                  mqtt_model::connect_frame_max(settings::kMqttClientIdMax, cfg::kMqttTopicMax,
                                                sizeof(mqtt_model::kOffline) - 1, settings::kMqttUserMax,
                                                settings::kMqttPassMax),
              "mqtt_out_buffer_bytes below the longest CONNECT frame");
static_assert(static_cast<std::size_t>(cfg::kMqttOutBufferBytes) >=
                  mqtt_model::publish_frame_max(cfg::kMqttTopicMax, mqtt_model::kOutPayloadMax),
              "mqtt_out_buffer_bytes below the longest sent frame");

QueueHandle_t s_queue = nullptr;
// s_queue was created with memory caps (PSRAM) and must be deleted with vQueueDeleteWithCaps.
bool s_queue_caps = false;
esp_mqtt_client_handle_t s_client = nullptr;
std::atomic<bool> s_connected{false};
std::atomic<uint32_t> s_dropped{0};
// mbedTLS allocator switched to PSRAM-first (once, before the first TLS client).
bool s_tls_alloc_set = false;

// mbedTLS calloc: PSRAM first, internal RAM when PSRAM has no block (the TLS record buffers alone
// are about 33 KB with this SDK: CONFIG_MBEDTLS_SSL_MAX_CONTENT_LEN 16384 in and out); internal RAM only on a board
// without PSRAM.
void *tls_calloc(size_t n, size_t size)
{
  if constexpr (!psram::kEnabled)
  {
    return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  return heap_caps_calloc_prefer(n, size, 2, psram::kCaps, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// mbedTLS free for both heaps (heap_caps_free also takes blocks of the default allocator).
void tls_free(void *ptr)
{
  heap_caps_free(ptr);
}

// Certificate hook of mode "none": called by esp-tls with the mbedtls_ssl_config after it set
// MBEDTLS_SSL_VERIFY_REQUIRED for the bundle; the broker certificate is then not checked.
esp_err_t attach_no_verify(void *conf)
{
  mbedtls_ssl_conf_authmode(static_cast<mbedtls_ssl_config *>(conf), MBEDTLS_SSL_VERIFY_NONE);
  return ESP_OK;
}

// Copies a received message into `ev`: Data when the topic and the whole payload fit the limits,
// Oversize otherwise (a message the client split into several events is Oversize too).
void copy_data(const esp_mqtt_event_t &e, Event &ev)
{
  const bool whole = e.total_data_len == e.data_len;
  if (!whole || e.topic_len <= 0 || static_cast<size_t>(e.topic_len) > cfg::kMqttTopicMax || e.data_len < 0 ||
      static_cast<size_t>(e.data_len) > cfg::kMqttPayloadMax)
  {
    ev.kind = EventKind::Oversize;
    return;
  }
  ev.kind = EventKind::Data;
  std::memcpy(ev.topic, e.topic, static_cast<size_t>(e.topic_len));
  ev.topic[e.topic_len] = '\0';
  std::memcpy(ev.data, e.data, static_cast<size_t>(e.data_len));
  ev.data_len = static_cast<uint16_t>(e.data_len);
}

// Translates the esp-tls error and the socket errno of a transport error into the detail the plugin model
// classifies (lib/plugins/mqtt_model classify_error): plain TCP goes through esp-tls as well, which reports a failed
// name lookup and a connect timeout as its own codes; a refused port shows only in errno.
void set_transport(const esp_mqtt_error_codes_t &h, mqtt_model::TransportDetail &out)
{
  const int err = h.esp_transport_sock_errno;
  out.dns = h.esp_tls_last_esp_err == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME;
  out.refused = err == ECONNREFUSED;
  out.timeout =
      h.esp_tls_last_esp_err == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT || err == ETIMEDOUT || err == EHOSTUNREACH;
}

// Event handler (client task): copies what the cluio task needs and queues it without waiting.  A full
// queue loses the event and counts it.  No logging here: the client task is not ours to slow down.
void on_event(void *, esp_event_base_t, int32_t id, void *data)
{
  const esp_mqtt_event_t *e = static_cast<const esp_mqtt_event_t *>(data);
  Event ev;
  switch (static_cast<esp_mqtt_event_id_t>(id))
  {
  case MQTT_EVENT_CONNECTED:
    s_connected.store(true, std::memory_order_release);
    ev.kind = EventKind::Connected;
    break;
  case MQTT_EVENT_DISCONNECTED:
    s_connected.store(false, std::memory_order_release);
    ev.kind = EventKind::Disconnected;
    break;
  case MQTT_EVENT_DATA:
    // Later parts of a split message: the first part already counted it as Oversize.
    if (e->current_data_offset != 0)
    {
      return;
    }
    copy_data(*e, ev);
    break;
  case MQTT_EVENT_ERROR:
    ev.kind = EventKind::Error;
    if (e->error_handle != nullptr)
    {
      ev.err_type = static_cast<uint8_t>(e->error_handle->error_type);
      ev.connect_code = static_cast<uint8_t>(e->error_handle->connect_return_code);
      ev.tls_error = e->error_handle->esp_tls_stack_err != 0 || e->error_handle->esp_tls_cert_verify_flags != 0;
      set_transport(*e->error_handle, ev.transport);
    }
    break;
  default:
    return;
  }
  if (s_queue == nullptr || xQueueSend(s_queue, &ev, 0) != pdPASS)
  {
    s_dropped.fetch_add(1, std::memory_order_relaxed);
  }
}

// Creates the event queue of one session: PSRAM, internal RAM with a log line when PSRAM has no room; internal RAM
// without a line on a board without PSRAM.
bool create_queue()
{
  s_queue_caps = false;
  if constexpr (psram::kEnabled)
  {
    s_queue = xQueueCreateWithCaps(cfg::kMqttEventQueueLen, sizeof(Event), psram::kHeapCaps);
    s_queue_caps = s_queue != nullptr;
    if (s_queue == nullptr)
    {
      LOGW(kTag, "event queue not in PSRAM, using internal RAM (%u B)",
           static_cast<unsigned>(cfg::kMqttEventQueueLen * sizeof(Event)));
    }
  }
  if (s_queue == nullptr)
  {
    s_queue = xQueueCreate(cfg::kMqttEventQueueLen, sizeof(Event));
  }
  if (s_queue == nullptr)
  {
    LOGE(kTag, "event queue alloc failed");
  }
  return s_queue != nullptr;
}

// Deletes the event queue after the client is gone (the handler no longer runs); the events left in it are discarded.
void delete_queue()
{
  if (s_queue == nullptr)
  {
    return;
  }
  if (s_queue_caps)
  {
    vQueueDeleteWithCaps(s_queue);
  }
  else
  {
    vQueueDelete(s_queue);
  }
  s_queue = nullptr;
  s_queue_caps = false;
}

// Fills the security part of the client configuration for "mqtts://".
void set_tls(const StartConfig &config, esp_mqtt_client_config_t &c)
{
  if (!s_tls_alloc_set)
  {
    mbedtls_platform_set_calloc_free(tls_calloc, tls_free);
    s_tls_alloc_set = true;
    LOGI(kTag, "mbedTLS memory: PSRAM first");
  }
  switch (config.verify)
  {
  case TlsVerify::Bundle:
    c.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
    break;
  case TlsVerify::Ca:
    c.broker.verification.certificate = config.ca_pem;
    c.broker.verification.certificate_len = config.ca_len;
    break;
  case TlsVerify::None:
    c.broker.verification.crt_bundle_attach = attach_no_verify;
    c.broker.verification.skip_cert_common_name_check = true;
    break;
  }
}

} // namespace

// Stages: queue, configuration, init, handler, start.  Every failure leaves no client and no queue behind.  The first
// successful start is a boot memory step (event queue, client, buffers, mqtt_task stack; mem_steps).
StartResult start(const StartConfig &config)
{
  if (s_client != nullptr)
  {
    return StartResult::Config;
  }
  const std::uint32_t mark = mem_steps::begin();
  if (!create_queue())
  {
    return StartResult::NoMemory;
  }
  esp_mqtt_client_config_t c = {};
  c.broker.address.uri = config.uri;
  // A board without mqtt_tls refuses "mqtts://" before start (load_broker()); its build links no TLS setup, no
  // mbedTLS hooks and no certificate bundle (about 70 KB of flash, op. 2026-10-23).
  if constexpr (board::kFeatures.mqtt_tls)
  {
    if (config.tls)
    {
      set_tls(config, c);
    }
  }
  c.credentials.client_id = config.client_id;
  // MQTT 3.1.1 sends a password only with a user name.
  if (config.user != nullptr && config.user[0] != '\0')
  {
    c.credentials.username = config.user;
    if (config.pass != nullptr && config.pass[0] != '\0')
    {
      c.credentials.authentication.password = config.pass;
    }
  }
  c.session.last_will.topic = config.lwt_topic;
  c.session.last_will.msg = mqtt_model::kOffline;
  c.session.last_will.qos = 1;
  c.session.last_will.retain = 1;
  c.session.keepalive = static_cast<int>(config.keepalive_s);
  c.network.timeout_ms = cfg::kMqttNetworkTimeoutMs;
  c.network.reconnect_timeout_ms = cfg::kMqttReconnectMs;
  c.task.priority = cfg::kTaskMqttClient.priority;
  c.task.stack_size = static_cast<int>(cfg::kTaskMqttClient.stack_bytes);
  c.buffer.size = cfg::kMqttInBufferBytes;
  c.buffer.out_size = cfg::kMqttOutBufferBytes;
  c.outbox.limit = cfg::kMqttOutboxLimitBytes;

  s_client = esp_mqtt_client_init(&c);
  if (s_client == nullptr)
  {
    LOGE(kTag, "client init failed");
    delete_queue();
    return StartResult::Config;
  }
  esp_err_t err = esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY, on_event, nullptr);
  if (err == ESP_OK)
  {
    err = esp_mqtt_client_start(s_client);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "client start failed: %s", esp_err_to_name(err));
    const esp_err_t destroyed = esp_mqtt_client_destroy(s_client);
    if (destroyed != ESP_OK)
    {
      LOGW(kTag, "client destroy: %s", esp_err_to_name(destroyed));
    }
    s_client = nullptr;
    delete_queue();
    return StartResult::Config;
  }
  mem_steps::end("mqtt client", kTag, mark);
  LOGI(kTag, "client started (%s)", config.tls ? "TLS" : "TCP");
  // The started client holds its one connection socket (while connecting or connected) until stop().
  sockets::set_used(sockets::Service::Mqtt, cfg::kMqttSockets);
  return StartResult::Ok;
}

// "offline" first (a clean disconnect does not trigger the last will), then stop and destroy, then the queue (the
// reverse order of start(), Z-742); the events of the old client are discarded with it.  The stop waits for the
// client lock (held by the client task while it connects); its time is logged above cfg::kMqttStopWarnMs (Z-574).
void stop(const char *status_topic)
{
  if (s_client == nullptr)
  {
    return;
  }
  if (s_connected.load(std::memory_order_acquire) && status_topic != nullptr && status_topic[0] != '\0')
  {
    if (esp_mqtt_client_publish(s_client, status_topic, mqtt_model::kOffline, 0, 1, 1) < 0)
    {
      LOGW(kTag, "offline status not sent");
    }
  }
  const int64_t start_us = esp_timer_get_time();
  esp_err_t err = esp_mqtt_client_stop(s_client);
  if (err != ESP_OK)
  {
    LOGW(kTag, "client stop: %s", esp_err_to_name(err));
  }
  err = esp_mqtt_client_destroy(s_client);
  if (err != ESP_OK)
  {
    LOGW(kTag, "client destroy: %s", esp_err_to_name(err));
  }
  const uint32_t ms = static_cast<uint32_t>((esp_timer_get_time() - start_us) / 1000);
  if (ms > cfg::kMqttStopWarnMs)
  {
    LOGW(kTag, "client stop took %u ms", static_cast<unsigned>(ms));
  }
  s_client = nullptr;
  sockets::set_used(sockets::Service::Mqtt, 0);
  s_connected.store(false, std::memory_order_release);
  delete_queue();
  LOGI(kTag, "client stopped");
}

// A client exists.
bool running()
{
  return s_client != nullptr;
}

// Non-blocking receive from the event queue.
bool take(Event &out)
{
  return s_queue != nullptr && xQueueReceive(s_queue, &out, 0) == pdPASS;
}

// esp_mqtt_client_subscribe_single returns the message id or a negative value.
bool subscribe(const char *topic, int qos)
{
  return s_client != nullptr && esp_mqtt_client_subscribe_single(s_client, topic, qos) >= 0;
}

// esp_mqtt_client_unsubscribe returns the message id or a negative value.
bool unsubscribe(const char *topic)
{
  return s_client != nullptr && esp_mqtt_client_unsubscribe(s_client, topic) >= 0;
}

// Sent in this task's context, bounded by the network timeout; skipped while not connected, so the call never waits
// for the client lock that a connecting client task holds.
bool publish(const char *topic, const char *payload, int qos, bool retain)
{
  return s_client != nullptr && s_connected.load(std::memory_order_acquire) &&
         esp_mqtt_client_publish(s_client, topic, payload, 0, qos, retain ? 1 : 0) >= 0;
}

// Counter of the handler.
uint32_t dropped_events()
{
  return s_dropped.load(std::memory_order_relaxed);
}

} // namespace plugins::mqtt
