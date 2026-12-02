#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <LittleFS.h>
#include "esp_wifi.h"
#include "esp_random.h"
#include "esp_https_server.h"
#include "esp_arduino_version.h"
#include "esp_idf_version.h"
#include "server_certs.h"

#ifdef S3_LCD
#include "s3-lcd.h"
#endif

#ifdef S3_SD
#include "s3-sd.h"
#include <StreamString.h>
#endif

#if defined(S3_LCD) || defined(LED_PIN)
#include <atomic>
#include "esp_netif.h"
#endif

#ifdef LED_PIN
#include "esp_timer.h"
#endif

#ifndef USB_DEBUG
#define USB_DEBUG 0
#endif

#if USB_DEBUG
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdarg.h>
#include <sys/socket.h>
#include <errno.h>
#endif

#if !USB_DEBUG && (CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3)
#include "soc/soc.h"
#include "soc/usb_serial_jtag_reg.h"
#endif

#if USB_DEBUG
// IDF errors normally go to UART0, which is not the S2 USB CDC debug port.
static int tlsDebugVprintf(const char *format, va_list args)
{
    char buffer[256];
    int length = vsnprintf(buffer, sizeof(buffer), format, args);
    if (length <= 0)
        return length;
    size_t outputLength = length < (int)sizeof(buffer) ? (size_t)length : sizeof(buffer) - 1;
    return (int)Serial.write((const uint8_t *)buffer, outputLength);
}

static void logTlsMemory(const char *stage)
{
    Serial.printf("[TLS] %s: free=%u largest_internal=%u\n", stage,
                  ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void httpsSessionCreated(esp_https_server_user_cb_arg_t *event)
{
    Serial.printf("[TLS] handshake OK: fd=%d\n", event->tls->sockfd);
    logTlsMemory("after handshake");
}

// Peek at the unencrypted ClientHello; TLS still receives the original bytes.
static const char *clientHelloSni(const uint8_t *data, size_t size,
                                  char *host, size_t hostSize)
{
    if (size < 5) return "incomplete";
    if (data[0] != 22) return "not ClientHello";
    size_t recordEnd = 5 + (((size_t)data[3] << 8) | data[4]);
    if (recordEnd > size) return "incomplete";
    if (recordEnd < 9 || data[5] != 1) return "not ClientHello";
    size_t helloEnd = 9 + (((size_t)data[6] << 16) | ((size_t)data[7] << 8) | data[8]);
    if (helloEnd > recordEnd) return "incomplete";
    size_t pos = 9 + 2 + 32; // version and random
    if (pos >= helloEnd) return "malformed";
    pos += 1 + data[pos]; // session ID
    if (pos + 2 > helloEnd) return "malformed";
    pos += 2 + (((size_t)data[pos] << 8) | data[pos + 1]); // cipher suites
    if (pos >= helloEnd) return "malformed";
    pos += 1 + data[pos]; // compression methods
    if (pos + 2 > helloEnd) return "no SNI";
    size_t extensionsEnd = pos + 2 + (((size_t)data[pos] << 8) | data[pos + 1]);
    pos += 2;
    if (extensionsEnd > helloEnd) return "malformed";
    while (pos + 4 <= extensionsEnd) {
        uint16_t type = ((uint16_t)data[pos] << 8) | data[pos + 1];
        size_t end = pos + 4 + (((size_t)data[pos + 2] << 8) | data[pos + 3]);
        if (end > extensionsEnd) return "malformed";
        if (type == 0) {
            size_t name = pos + 6;
            if (name + 3 > end || data[name] != 0) return "malformed SNI";
            size_t length = ((size_t)data[name + 1] << 8) | data[name + 2];
            name += 3;
            if (!length || name + length > end || length >= hostSize) return "malformed SNI";
            memcpy(host, data + name, length);
            host[length] = 0;
            return host;
        }
        pos = end;
    }
    return "no SNI";
}

static __attribute__((noinline)) const char *probeClientHelloSni(int sockfd, char *host, size_t hostSize)
{
    uint8_t hello[3072];
    const char *sni = "unavailable";
    for (int attempt = 0; attempt < 10; ++attempt) {
        int size = recv(sockfd, hello, sizeof(hello), MSG_PEEK | MSG_DONTWAIT);
        if (size > 0) {
            sni = clientHelloSni(hello, (size_t)size, host, hostSize);
            if (strcmp(sni, "incomplete") != 0) break;
        } else if (size == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            sni = "socket closed";
            break;
        }
        delay(10);
    }
    return sni;
}

extern "C" int __real_esp_tls_server_session_create(esp_tls_cfg_server_t *, int, esp_tls_t *);
extern "C" int __wrap_esp_tls_server_session_create(esp_tls_cfg_server_t *cfg,
                                                      int sockfd, esp_tls_t *tls)
{
    char host[256];
    const char *sni = probeClientHelloSni(sockfd, host, sizeof(host));
    Serial.printf("[TLS] ClientHello fd=%d sni=%s\n", sockfd, sni);
    logTlsMemory("before handshake");
    int result = __real_esp_tls_server_session_create(cfg, sockfd, tls);
    Serial.printf("[TLS] handshake fd=%d sni=%s result=%d\n", sockfd, sni, result);
    if (result != 0)
        logTlsMemory("handshake failed");
    return result;
}
#endif

httpd_handle_t httpsServer = NULL;

static const char *AP_SSID = "ESP32_PORTAL";
static const char *AP_PASSWORD = "12345678";
static const char *PORTAL_REDIRECT_URL = "http://192.168.4.1/";

static const char *PAYLOAD_MIRROR_PREFIX = "/ps5-payloads-mirror/";
static const char *PAYLOAD_LOCAL_PREFIX = "/pldmrr/";

static const IPAddress AP_IP(192, 168, 4, 1);
static const IPAddress AP_GATEWAY(192, 168, 4, 1);
static const IPAddress AP_SUBNET(255, 255, 255, 0);

// Keep the portal, PS5 connectivity test, and Windows connectivity test local.
bool portalDnsAllowed(const String &domain)
{
    return domain == "manuals.playstation.net" ||
           domain == "ena.net.playstation.net" ||
           domain == "www.msftconnecttest.com";
}

DNSServer dnsServer;
WebServer webServer(80);

static const char *NO_CACHE_VALUE =
    "no-store, no-cache, must-revalidate, max-age=0";

// Initialized before either server starts; stable for the entire boot.
static char manifestVersion[17];

#if defined(S3_LCD) || defined(LED_PIN)
static std::atomic<esp_netif_t *> activityInterface{nullptr};
#ifdef S3_LCD
static std::atomic<uint32_t> lcdActivityPending{0};
#endif
#ifdef LED_PIN
static std::atomic<uint32_t> ledActivityPending{0};
#endif

static void recordWifiActivity(esp_netif_t *netif, size_t len, esp_err_t result)
{
    if (result == ESP_OK && len > 0 && netif && netif == activityInterface.load(std::memory_order_relaxed)) {
#ifdef S3_LCD
        lcdActivityPending.store(1, std::memory_order_relaxed);
#endif
#ifdef LED_PIN
        ledActivityPending.store(1, std::memory_order_relaxed);
#endif
    }
}

// The bundled ESP-IDF Wi-Fi driver receives through the first function and lwIP
// sends through the second. Keep buffer ownership and return values with ESP-IDF.
extern "C" esp_err_t __real_esp_netif_receive(esp_netif_t *netif, void *buffer, size_t len, void *eb);
extern "C" esp_err_t __wrap_esp_netif_receive(esp_netif_t *netif, void *buffer, size_t len, void *eb);
extern "C" esp_err_t __real_esp_netif_transmit_wrap(esp_netif_t *netif, void *data, size_t len, void *netstackBuffer);
extern "C" esp_err_t __wrap_esp_netif_transmit_wrap(esp_netif_t *netif, void *data, size_t len, void *netstackBuffer);

extern "C" esp_err_t __wrap_esp_netif_receive(esp_netif_t *netif, void *buffer, size_t len, void *eb)
{
    const esp_err_t result = __real_esp_netif_receive(netif, buffer, len, eb);
    recordWifiActivity(netif, len, result);
    return result;
}

extern "C" esp_err_t __wrap_esp_netif_transmit_wrap(esp_netif_t *netif, void *data, size_t len, void *netstackBuffer)
{
    const esp_err_t result = __real_esp_netif_transmit_wrap(netif, data, len, netstackBuffer);
    recordWifiActivity(netif, len, result);
    return result;
}
#endif

#ifdef LED_PIN
#ifndef LED_ON_LEVEL
#define LED_ON_LEVEL LOW
#endif

static bool ledTimerRunning;

static void ledTimerTick(void *)
{
    static constexpr uint32_t ON_MS = 50;
    static constexpr uint32_t OFF_MS = 50;
    static uint32_t changedAt;
    static bool lit;
    static bool pending;

    pending |= ledActivityPending.exchange(0, std::memory_order_relaxed) != 0;
    const uint32_t now = millis();
    const uint32_t elapsed = now - changedAt;
    if (lit && elapsed >= ON_MS) {
        lit = false;
        changedAt = now;
        digitalWrite(LED_PIN, !LED_ON_LEVEL);
    } else if (!lit && pending && elapsed >= OFF_MS) {
        lit = true;
        pending = false;
        changedAt = now;
        digitalWrite(LED_PIN, LED_ON_LEVEL);
    }
}

static void startLedTimer()
{
    esp_timer_create_args_t config = {};
    config.callback = ledTimerTick;
    config.dispatch_method = ESP_TIMER_TASK;
    config.name = "wifi_activity_led";
    config.skip_unhandled_events = true;
    esp_timer_handle_t timer;
    esp_err_t result = esp_timer_create(&config, &timer);
    if (result == ESP_OK) {
        result = esp_timer_start_periodic(timer, 10000);
        if (result != ESP_OK) {
            esp_timer_delete(timer);
        }
    }
    ledTimerRunning = result == ESP_OK;
    if (!ledTimerRunning) {
        Serial.printf("LED timer failed: %s\n", esp_err_to_name(result));
    }
}
#endif

static void setHttpsNoCacheHeaders(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", NO_CACHE_VALUE);
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");
}

static void setHttpNoCacheHeaders()
{
    webServer.sendHeader("Cache-Control", NO_CACHE_VALUE);
    webServer.sendHeader("Pragma", "no-cache");
    webServer.sendHeader("Expires", "0");
}

static void logHeap(const char *context)
{
    Serial.printf(
        "[HEAP] %s: free=%u, min=%u\n",
        context,
        ESP.getFreeHeap(),
        ESP.getMinFreeHeap()
    );
}

static void logHttpRequest()
{
    const char *method = webServer.method() == HTTP_GET ? "GET" :
                         webServer.method() == HTTP_POST ? "POST" : "OTHER";

    Serial.printf("[HTTP] %s %s", method, webServer.uri().c_str());

    for (int i = 0; i < webServer.args(); i++)
    {
        Serial.printf(
            "%c%s=%s",
            i == 0 ? '?' : '&',
            webServer.argName(i).c_str(),
            webServer.arg(i).c_str()
        );
    }

    Serial.println();
}

static String getMimeType(const String &path)
{
    if (path.endsWith(".html") || path.endsWith(".htm"))
        return "text/html; charset=utf-8";
    if (path.endsWith(".css"))
        return "text/css";
    if (path.endsWith(".js") || path.endsWith(".mjs"))
        return "application/javascript";
    if (path.endsWith(".json"))
        return "application/json";
    if (path.endsWith(".png"))
        return "image/png";
    if (path.endsWith(".jpg") || path.endsWith(".jpeg"))
        return "image/jpeg";
    if (path.endsWith(".gif"))
        return "image/gif";
    if (path.endsWith(".svg"))
        return "image/svg+xml";
    if (path.endsWith(".ico"))
        return "image/x-icon";
    if (path.endsWith(".appcache") || path.endsWith(".manifest") || path.endsWith(".cache"))
        return "text/cache-manifest";
    if (path.endsWith(".woff"))
        return "font/woff";
    if (path.endsWith(".woff2"))
        return "font/woff2";

    return "application/octet-stream";
}

static String normalizePath(const char *uri)
{
    String path = uri;

    int q = path.indexOf('?');
    if (q >= 0)
        path = path.substring(0, q);

    if (path.length() == 0)
        path = "/";

    return path;
}

static bool isRegularFile(File &file)
{
    return file && !file.isDirectory();
}

static String buildDynamicManifest(Stream &file)
{
    // The signature must remain first; only version comments are replaced.
    String manifest = file.readStringUntil('\n');
    manifest += '\n';

    manifest += "# VERSION ";
    manifest += manifestVersion;
    manifest += '\n';

    while (file.available())
    {
        String line = file.readStringUntil('\n');
        String comment = line;
        comment.trim();
        if (comment == "# VERSION" || comment.startsWith("# VERSION ") ||
            comment.startsWith("# VERSION\t"))
            continue;
        manifest += line;
        manifest += '\n';
    }

    Serial.printf("[MANIFEST] version=%s\n", manifestVersion);
    return manifest;
}

#ifdef S3_SD
static bool sdRequestPath(String &path)
{
    if (path.startsWith(PAYLOAD_MIRROR_PREFIX))
        path = "/" + path.substring(strlen(PAYLOAD_MIRROR_PREFIX));
    else if (path.startsWith(PAYLOAD_LOCAL_PREFIX))
        path = "/" + path.substring(strlen(PAYLOAD_LOCAL_PREFIX));
    else
        return false;
    return true;
}

static int openSdFile(String &path, s3Sd::File &file, bool &gzip)
{
    // Keep requests inside this card's root and reject alternate FAT drives.
    if (path.indexOf(':') >= 0 || path.indexOf('\\') >= 0 ||
        path.indexOf("/../") >= 0 || path.endsWith("/..") ||
        path.indexOf("/./") >= 0 || path.endsWith("/."))
        return 400;
    if (path.endsWith("/"))
        path += "index.html";
    int status = 404;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (getMimeType(path) != "text/cache-manifest") {
            status = s3Sd::open(path + ".gz", file);
            if (status == 200) {
                gzip = true;
                return status;
            }
            if (status != 404)
                return status;
        }
        status = s3Sd::open(path, file);
        if (status != 404)
            return status;
        path += "/index.html";
    }
    return status;
}

static bool sdManifest(s3Sd::File &file, String &manifest)
{
    StreamString contents;
    if (file.size > UINT32_MAX || !contents.reserve(size_t(file.size)))
        return false;
    char buffer[1024];
    while (file.position < file.size) {
        int length = s3Sd::read(file, buffer, sizeof(buffer));
        if (length <= 0 || contents.write(reinterpret_cast<uint8_t *>(buffer), length) != size_t(length))
            return false;
    }
    manifest = buildDynamicManifest(contents);
    return true;
}

static esp_err_t serveSdHttps(httpd_req_t *req, String path)
{
    s3Sd::File file;
    bool gzip = false;
    int status = openSdFile(path, file, gzip);
    char buffer[1024];
    int length = status == 200 ? s3Sd::read(file, buffer, sizeof(buffer)) : -1;
    if (status == 200 && length < 0)
        status = 503;
    setHttpsNoCacheHeaders(req);
    if (status != 200) {
        httpd_resp_set_status(req, status == 404 ? "404 Not Found" : status == 400 ? "400 Bad Request" : "503 Service Unavailable");
        return httpd_resp_send(req, "SD file unavailable", HTTPD_RESP_USE_STRLEN);
    }
    if (getMimeType(path) == "text/cache-manifest") {
        file.position = 0;
        String manifest;
        if (!sdManifest(file, manifest)) {
            httpd_resp_set_status(req, "503 Service Unavailable");
            return httpd_resp_send(req, "SD file changed or read failed", HTTPD_RESP_USE_STRLEN);
        }
        httpd_resp_set_type(req, "text/cache-manifest; charset=utf-8");
        return httpd_resp_send(req, manifest.c_str(), manifest.length());
    }
    httpd_resp_set_type(req, getMimeType(path).c_str());
    if (gzip)
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    while (length > 0) {
        if (httpd_resp_send_chunk(req, buffer, length) != ESP_OK)
            return ESP_FAIL;
        length = s3Sd::read(file, buffer, sizeof(buffer));
    }
    // After headers have been sent, closing without a final chunk signals failure.
    if (length < 0)
        return ESP_FAIL;
    return httpd_resp_send_chunk(req, nullptr, 0);
}

static void serveSdHttp(String path)
{
    s3Sd::File file;
    bool gzip = false;
    int status = openSdFile(path, file, gzip);
    char buffer[1024];
    int length = status == 200 ? s3Sd::read(file, buffer, sizeof(buffer)) : -1;
    if (status == 200 && length < 0)
        status = 503;
    setHttpNoCacheHeaders();
    if (status != 200) {
        webServer.send(status, "text/plain", "SD file unavailable");
        return;
    }
    if (getMimeType(path) == "text/cache-manifest") {
        file.position = 0;
        String manifest;
        if (sdManifest(file, manifest))
            webServer.send(200, "text/cache-manifest; charset=utf-8", manifest);
        else
            webServer.send(503, "text/plain", "SD file changed or read failed");
        return;
    }
    if (gzip)
        webServer.sendHeader("Content-Encoding", "gzip");
    const bool chunked = file.size > SIZE_MAX;
    webServer.setContentLength(chunked ? CONTENT_LENGTH_UNKNOWN : size_t(file.size));
    webServer.send(200, getMimeType(path), "");
    auto client = webServer.client();
    while (length > 0) {
        if (chunked) {
            webServer.sendContent(buffer, length);
            if (!client.connected())
                return;
        } else if (client.write(reinterpret_cast<uint8_t *>(buffer), length) != size_t(length)) {
            client.stop();
            return;
        }
        length = s3Sd::read(file, buffer, sizeof(buffer));
    }
    if (length < 0)
        client.stop();
    else if (chunked)
        webServer.sendContent("", 0);
}
#endif

esp_err_t httpsFileHandler(httpd_req_t *req)
{
    logHeap("HTTPS file begin");

    Serial.printf(
        "[HTTPS] method=%d uri=%s\n",
        req->method,
        req->uri
    );

    char buf[256];

    if (httpd_req_get_hdr_value_str(req, "Host", buf, sizeof(buf)) == ESP_OK)
        Serial.printf("[HTTPS] Host: %s\n", buf);

    if (httpd_req_get_hdr_value_str(req, "User-Agent", buf, sizeof(buf)) == ESP_OK)
        Serial.printf("[HTTPS] UA: %s\n", buf);

    String path = normalizePath(req->uri);

#ifdef S3_SD
    if (sdRequestPath(path))
        return serveSdHttps(req, path);
#endif

    if (path.startsWith(PAYLOAD_MIRROR_PREFIX))
    {
        String originalPath = path;
        path = String(PAYLOAD_LOCAL_PREFIX) +
               path.substring(strlen(PAYLOAD_MIRROR_PREFIX));

        Serial.printf(
            "[HTTPS] Rewrite: %s -> %s\n",
            originalPath.c_str(),
            path.c_str()
        );
    }

    File file;

    if (path.endsWith("/"))
    {
        path += "index.html";
    }
    else
    {
        file = LittleFS.open(path, "r");

        if (!isRegularFile(file))
        {
            if (file)
                file.close();

            String indexPath = path + "/index.html";
            if (LittleFS.exists(indexPath))
                path = indexPath;
        }
    }

    bool gzip = false;
    String gzPath = path + ".gz";
    File gzFile;
    if (getMimeType(path) != "text/cache-manifest")
        gzFile = LittleFS.open(gzPath, "r");

    if (isRegularFile(gzFile)) {
        if (file)
            file.close();
        file = gzFile;
        gzip = true;
    } else {
        if (gzFile)
            gzFile.close();
        if (!isRegularFile(file))
            file = LittleFS.open(path, "r");
    }

    if (!isRegularFile(file))
    {
        if (file)
            file.close();

        Serial.printf("[HTTPS] 404: %s", path.c_str());

        if (path.startsWith("/document/") && path.indexOf("/ps5") >= 0)
        {
            Serial.printf(" | Redirect: %s -> %s\n", path.c_str(), PORTAL_REDIRECT_URL);

            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", PORTAL_REDIRECT_URL);
            httpd_resp_set_hdr(req, "Connection", "close");
            httpd_resp_send(req, nullptr, 0);
            // The redirect is complete; release the TLS session immediately.
            return ESP_FAIL;
        }
        else
        {
            Serial.print("\n");

            httpd_resp_set_status(req, "404 Not Found");
            httpd_resp_set_type(req, "text/plain");
            httpd_resp_send(req, "404 Not Found", HTTPD_RESP_USE_STRLEN);
        }
/*
        Serial.printf("[HTTPS] 302: %s\n", path.c_str());
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", PORTAL_REDIRECT_URL);
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_send(req, nullptr, 0);
*/
        return ESP_OK;
    }

    if (getMimeType(path) == "text/cache-manifest")
    {
        String manifest = buildDynamicManifest(file);
        file.close();
        setHttpsNoCacheHeaders(req);
        httpd_resp_set_type(req, "text/cache-manifest; charset=utf-8");
        esp_err_t result = httpd_resp_send(req, manifest.c_str(), manifest.length());
        logHeap("HTTPS manifest end");
        return result;
    }

    if (gzip) {
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    }

    httpd_resp_set_type(req, getMimeType(path).c_str());

    char buffer[1024];

    while (file.available())
    {
        size_t len = file.readBytes(buffer, sizeof(buffer));

        if (httpd_resp_send_chunk(req, buffer, len) != ESP_OK)
        {
            file.close();
            return ESP_FAIL;
        }
    }

    file.close();

    httpd_resp_send_chunk(req, NULL, 0);
    logHeap("HTTPS file end");

    return ESP_OK;
}

static esp_err_t httpsFixedUrlHandler(httpd_req_t *req)
{
    logHeap("HTTPS fixed URL");
    setHttpsNoCacheHeaders(req);

    String uri = req->uri;

    if (uri == "/generate_204" || uri == "/gen_204")
    {
        httpd_resp_set_status(req, "204 No Content");
        return httpd_resp_send(req, nullptr, 0);
    }

    if (uri == "/hotspot-detect.html")
        httpd_resp_set_type(req, "text/html");
    else
        httpd_resp_set_type(req, "text/plain");

    if (uri == "/connecttest.txt")
        return httpd_resp_send(req, "Microsoft Connect Test", HTTPD_RESP_USE_STRLEN);

    if (uri == "/ncsi.txt")
        return httpd_resp_send(req, "Microsoft NCSI", HTTPD_RESP_USE_STRLEN);

    return httpd_resp_send(req, "Success", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t httpsRemoteLogHandler(httpd_req_t *req)
{
    Serial.printf(
        "[HTTPS REMOTE LOG] uri=%s content_len=%d\n",
        req->uri,
        req->content_len
    );
    Serial.print("[HTTPS REMOTE LOG BODY] ");

    char buffer[1024];
    int remaining = req->content_len;

    while (remaining > 0)
    {
        int len = httpd_req_recv(
            req,
            buffer,
            min(remaining, (int)sizeof(buffer))
        );

        if (len <= 0)
        {
            if (len == HTTPD_SOCK_ERR_TIMEOUT)
                continue;

            Serial.println("\n[HTTPS REMOTE LOG] receive failed");
            return ESP_FAIL;
        }

        Serial.write((const uint8_t *)buffer, len);
        remaining -= len;
    }

    Serial.println();
    setHttpsNoCacheHeaders(req);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "OK", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t httpsNetworkTestHandler(httpd_req_t *req)
{
    logHeap("HTTPS network test");

    Serial.printf(
        "[HTTPS %s] uri=%s content_len=%d\n",
        req->method == HTTP_GET ? "GET" : "POST",
        req->uri,
        req->content_len
    );

    char buffer[1024];
    int remaining = req->content_len;

    while (remaining > 0)
    {
        int len = httpd_req_recv(
            req,
            buffer,
            min(remaining, (int)sizeof(buffer))
        );

        if (len <= 0)
        {
            if (len == HTTPD_SOCK_ERR_TIMEOUT)
                continue;

            return ESP_FAIL;
        }

        remaining -= len;
    }

    setHttpsNoCacheHeaders(req);
    httpd_resp_set_type(req, "text/plain");

    return httpd_resp_send(
        req,
        "OK",
        HTTPD_RESP_USE_STRLEN
    );
}

bool setupHttpsServer()
{
    httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
#if USB_DEBUG
    config.user_cb = httpsSessionCreated;
    logTlsMemory("before HTTPS start");
#endif

    config.transport_mode = HTTPD_SSL_TRANSPORT_SECURE;
    config.port_secure = 443;

    config.cacert_pem = server_crt;
    config.cacert_len = server_crt_len;

    config.prvtkey_pem = server_key;
    config.prvtkey_len = server_key_len;

    config.httpd.uri_match_fn = httpd_uri_match_wildcard;
    config.httpd.max_uri_handlers = 12;
    // config.httpd.max_open_sockets = 2;
    // config.httpd.backlog_conn = 2;

    Serial.printf(
        "cert len: %u, last: %02X\n",
        (unsigned)server_crt_len,
        server_crt[server_crt_len - 1]
    );

    Serial.printf(
        "key len: %u, last: %02X\n",
        (unsigned)server_key_len,
        server_key[server_key_len - 1]
    );

    Serial.println("Starting httpd_ssl_start...");

    esp_err_t err = httpd_ssl_start(
        &httpsServer,
        &config
    );

    if (err != ESP_OK) {
#if USB_DEBUG
        logTlsMemory("HTTPS start failed");
#endif
        Serial.printf(
            "HTTPS start failed: %s\n",
            esp_err_to_name(err)
        );

        return false;
    }

    Serial.println("HTTPS socket started");
#if USB_DEBUG
    logTlsMemory("HTTPS listening");
#endif

    httpd_uri_t netstart_uri = {
        .uri       = "/netstart/icst",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t generate_uri = {
        .uri       = "/generate_204",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t gen_uri = {
        .uri       = "/gen_204",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t hotspot_uri = {
        .uri       = "/hotspot-detect.html",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t connecttest_uri = {
        .uri       = "/connecttest.txt",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t redirect_uri = {
        .uri       = "/redirect",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t ncsi_uri = {
        .uri       = "/ncsi.txt",
        .method    = HTTP_GET,
        .handler   = httpsFixedUrlHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t post_uri = {
        .uri       = "/networktest/*",
        .method    = HTTP_POST,
        .handler   = httpsNetworkTestHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t networktest_get_uri = {
        .uri       = "/networktest/*",
        .method    = HTTP_GET,
        .handler   = httpsNetworkTestHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t remote_log_uri = {
        .uri       = "/__poops_log",
        .method    = HTTP_POST,
        .handler   = httpsRemoteLogHandler,
        .user_ctx  = NULL
    };

    httpd_uri_t file_uri = {
        .uri       = "/*",
        .method    = HTTP_GET,
        .handler   = httpsFileHandler,
        .user_ctx  = NULL
    };

    const httpd_uri_t *handlers[] = {
        &netstart_uri,
        &generate_uri,
        &gen_uri,
        &hotspot_uri,
        &connecttest_uri,
        &redirect_uri,
        &ncsi_uri,
        &post_uri,
        &networktest_get_uri,
        // &remote_log_uri,
        &file_uri
    };

    for (size_t i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++)
    {
        err = httpd_register_uri_handler(httpsServer, handlers[i]);

        if (err != ESP_OK)
        {
            Serial.printf(
                "HTTPS route registration failed: method=%d uri=%s error=%s\n",
                handlers[i]->method,
                handlers[i]->uri,
                esp_err_to_name(err)
            );
            httpd_ssl_stop(httpsServer);
            httpsServer = NULL;
            return false;
        }
    }

    Serial.println("HTTPS: OK");

    return true;
}

void httpFileHandler()
{
    logHeap("HTTP file begin");
    logHttpRequest();

    String path = normalizePath(webServer.uri().c_str());

    if (path.startsWith("/networktest/"))
    {
        httpNetworkTestHandler();
        return;
    }

#ifdef S3_SD
    if (sdRequestPath(path)) {
        serveSdHttp(path);
        return;
    }
#endif

    if (path.startsWith(PAYLOAD_MIRROR_PREFIX))
    {
        String originalPath = path;

        path = String(PAYLOAD_LOCAL_PREFIX) +
               path.substring(strlen(PAYLOAD_MIRROR_PREFIX));

        Serial.printf(
            "[HTTP] Rewrite: %s -> %s\n",
            originalPath.c_str(),
            path.c_str()
        );
    }

    if (path.endsWith("/"))
    {
        path += "index.html";
    }
    else
    {
        if (!LittleFS.exists(path))
        {
            String indexPath = path + "/index.html";

            if (LittleFS.exists(indexPath))
                path = indexPath;
        }
    }

    bool gzip = false;

    String gzPath = path + ".gz";

    File file;
    if (getMimeType(path) != "text/cache-manifest")
        file = LittleFS.open(gzPath, "r");

    if (file && !file.isDirectory()) {
        gzip = true;
    } else {
        file = LittleFS.open(path, "r");
    }

    if (!file || file.isDirectory())
    {
        if (file)
            file.close();

        Serial.printf("[HTTP] 404: %s", path.c_str());

        if (path.startsWith("/document/") && (path.indexOf("/ps5") >= 0 || path.indexOf("/ps4") >= 0))
        {
            Serial.printf(" | Redirect: %s -> %s\n", path.c_str(), PORTAL_REDIRECT_URL);

            webServer.sendHeader("Location", PORTAL_REDIRECT_URL, true);
            webServer.send(302, "text/plain", "");
        }
        else
        {
            Serial.print("\n");

            webServer.send(404, "text/plain", "404 Not Found");
        }
/*
        Serial.printf("[HTTP] 302: %s\n", path.c_str());
        webServer.sendHeader("Location", PORTAL_REDIRECT_URL, true);
        webServer.sendHeader("Cache-Control", "no-store");
        webServer.send(302, "text/plain", "");
*/
        return;
    }

    String contentType = getMimeType(path);

    if (contentType == "text/cache-manifest")
    {
        String manifest = buildDynamicManifest(file);
        file.close();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/cache-manifest; charset=utf-8", manifest);
        logHeap("HTTP manifest end");
        return;
    }

    if (gzip && contentType == "application/octet-stream")
        webServer.sendHeader("Content-Encoding", "gzip");

    webServer.streamFile(file, contentType);

    file.close();
    logHeap("HTTP file end");
}

static void httpRemoteLogHandler()
{
    String body = webServer.arg("plain");
    Serial.printf(
        "[HTTP REMOTE LOG] uri=%s content_len=%u\n",
        webServer.uri().c_str(),
        (unsigned)body.length()
    );
    Serial.print("[HTTP REMOTE LOG BODY] ");
    Serial.println(body);

    setHttpNoCacheHeaders();
    webServer.send(200, "text/plain", "OK");
}

static void httpNetworkTestHandler()
{
    logHeap("HTTP network test");
    logHttpRequest();

    Serial.printf(
        "[HTTP] content_len=%d\n",
        webServer.client().available()
    );

    setHttpNoCacheHeaders();
    webServer.send(200, "text/plain", "OK");
}

void setupWebServer()
{
    webServer.on("/generate_204", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(204);
    });

    webServer.on("/gen_204", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(204);
    });

    webServer.on("/hotspot-detect.html", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/html", "Success");
    });

    webServer.on("/connecttest.txt", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/plain", "Microsoft Connect Test");
    });

    webServer.on("/ncsi.txt", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/plain", "Microsoft NCSI");
    });

    webServer.on("/redirect", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/plain", "Success");
    });

    webServer.on("/netstart/icst", HTTP_GET, [](){
        logHttpRequest();
        setHttpNoCacheHeaders();
        webServer.send(200, "text/plain", "Success");
    });

    // webServer.on("/__poops_log", HTTP_POST, httpRemoteLogHandler);

    webServer.onNotFound(httpFileHandler);

    webServer.begin();

    Serial.println("HTTP: OK");
}

void setup()
{
#if !USB_DEBUG && (CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3)
    // Disconnect the fixed-function USB Serial/JTAG PHY after ROM startup.
    CLEAR_PERI_REG_MASK(
        USB_SERIAL_JTAG_CONF0_REG,
        USB_SERIAL_JTAG_USB_PAD_ENABLE
    );
#endif

#ifdef LED_PIN
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, !LED_ON_LEVEL);
#endif

    Serial.begin(115200);

#ifdef LED_PIN
    startLedTimer();
#endif

    delay(1000);
#if USB_DEBUG
    esp_log_set_vprintf(tlsDebugVprintf);
#endif
    
    Serial.printf(
        "Arduino ESP32: %d.%d.%d\n",
        ESP_ARDUINO_VERSION_MAJOR,
        ESP_ARDUINO_VERSION_MINOR,
        ESP_ARDUINO_VERSION_PATCH
    );

    Serial.print("IDF version: ");
    Serial.println(IDF_VER);

    Serial.printf("Flash size: %d MB\n", ESP.getFlashChipSize()/1024/1024);

    Serial.println();
    Serial.println("BOOT");

#ifdef S3_LCD
    s3Lcd::begin(AP_SSID, AP_PASSWORD, "WebKit Autoloader", "v0.8.4-0");
#endif

#ifdef S3_SD
    s3Sd::begin();
#endif

    const bool storageReady = LittleFS.begin(false, "/littlefs", 10, "littlefs");
    if (!storageReady) {
        Serial.println("LittleFS mount failed");
    }
    else {
        Serial.println("LittleFS mounted");
    }

    WiFi.persistent(false);

    WiFi.mode(WIFI_OFF);

    delay(200);

    // esp_wifi_set_max_tx_power(78);
    WiFi.mode(WIFI_AP);

#if defined(S3_LCD) || defined(LED_PIN)
    activityInterface.store(esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"), std::memory_order_relaxed);
#endif

    bool configResult = WiFi.softAPConfig(
        AP_IP,
        AP_GATEWAY,
        AP_SUBNET
    );

    Serial.printf(
        "softAPConfig: %s\n",
        configResult ? "OK" : "FAILED"
    );

    bool apResult = WiFi.softAP(
        AP_SSID,
        AP_PASSWORD
    );

    Serial.printf(
        "softAP: %s\n",
        apResult ? "OK" : "FAILED"
    );

    if (!apResult) {
#ifdef S3_LCD
        s3Lcd::showNetwork("Wi-Fi failed");
#endif
        while (true) {
            delay(1000);
        }
    }

    Serial.print("AP IP: ");
    Serial.println(WiFi.softAPIP());

    Serial.printf(
        "SSID: %s\n",
        WiFi.softAPSSID().c_str()
    );

    Serial.printf(
        "Channel: %d\n",
        WiFi.channel()
    );

    Serial.printf(
        "MAC: %s\n",
        WiFi.softAPmacAddress().c_str()
    );

    Serial.println("Starting DNS");

    dnsServer.setTTL(30);
    dnsServer.setErrorReplyCode(DNSReplyCode::NonExistentDomain);
    bool dnsResult =
        dnsServer.start(
            53,
            "*",
            AP_IP
        );

    Serial.printf(
        "DNS: %s\n",
        dnsResult ? "OK" : "FAILED"
    );

    snprintf(manifestVersion, sizeof(manifestVersion), "%08lx%08lx",
             (unsigned long)esp_random(), (unsigned long)esp_random());
    Serial.printf("[MANIFEST] boot version=%s\n", manifestVersion);

    Serial.println("Starting WebServer");

    setupWebServer();

    Serial.println("Starting HTTPS Server");

#ifdef S3_LCD
    const bool httpsReady = setupHttpsServer();
    const char *warning = nullptr;
    if (!storageReady) {
        warning = "Storage unavailable";
    } else if (!dnsResult) {
        warning = "DNS unavailable";
    } else if (!httpsReady) {
        warning = "HTTPS unavailable";
    }
    s3Lcd::showNetwork(warning);
#else
    setupHttpsServer();
#endif

    Serial.println("READY");
}

void loop()
{
    dnsServer.processNextRequest();
#ifdef S3_LCD
    s3Lcd::update(lcdActivityPending.exchange(0, std::memory_order_relaxed) != 0);
#endif
#ifdef LED_PIN
    if (!ledTimerRunning) {
        ledTimerTick(nullptr);
    }
#endif
    webServer.handleClient();

    delay(2);
}
