#include "epin_tool.h"
#include "mcp_server.h"
#include "settings.h"
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>

static const char* EPIN_URL = "https://script.google.com/macros/s/AKfycbwiEMT1QRTMPeMtyNt89DXOxEIlyc9bz1OM0K1yLNoSPfcyf0n3gnugJNhCXTFksuXr/exec";

// POST ke Apps Script, lalu ambil jawabannya lewat GET pada alamat redirect
static std::string EpinPost(const std::string& body) {
    esp_http_client_config_t cfg = {};
    cfg.url = EPIN_URL;
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = 20000;
    cfg.buffer_size = 2048;
    cfg.buffer_size_tx = 2048;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_redirect = true;
    auto client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Content-Type", "text/plain");
    std::string out;
    if (esp_http_client_open(client, body.size()) == ESP_OK &&
        esp_http_client_write(client, body.data(), body.size()) == (int)body.size()) {
        esp_http_client_fetch_headers(client);
        int code = esp_http_client_get_status_code(client);
        if (code == 302 || code == 303) {
            esp_http_client_set_redirection(client);
            esp_http_client_close(client);
            esp_http_client_set_method(client, HTTP_METHOD_GET);
            esp_http_client_delete_header(client, "Content-Type");
            if (esp_http_client_open(client, 0) == ESP_OK) {
                esp_http_client_fetch_headers(client);
                code = esp_http_client_get_status_code(client);
            }
        }
        if (code == 200) {
            char buf[256];
            int n;
            while (out.size() < 4096 && (n = esp_http_client_read(client, buf, sizeof(buf))) > 0) out.append(buf, n);
        }
    }
    esp_http_client_cleanup(client);
    return out;
}

static std::string EpinCall(const char* action, const char* key, const std::string& value) {
    cJSON* req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "action", action);
    cJSON_AddStringToObject(req, key, value.c_str());
    char* text = cJSON_PrintUnformatted(req);
    std::string res = EpinPost(text);
    cJSON_free(text);
    cJSON_Delete(req);
    return res.empty() ? "{\"status\":\"error\",\"message\":\"Server E-Pin tidak terjangkau\"}" : res;
}

void RegisterEpinTools() {
    auto& mcp = McpServer::GetInstance();

    mcp.AddTool("self.epin.hubungkan",
        "Hubungkan perangkat ke akun E-Pin memakai kode 6 digit dari aplikasi E-Pin.",
        PropertyList({Property("kode", kPropertyTypeString)}),
        [](const PropertyList& p) -> ReturnValue {
            std::string res = EpinCall("ptPair", "code", p["kode"].value<std::string>());
            cJSON* json = cJSON_Parse(res.c_str());
            cJSON* device = cJSON_GetObjectItem(json, "device");
            bool ok = cJSON_IsString(device);
            if (ok) Settings("epin", true).SetString("device", device->valuestring);
            cJSON_Delete(json);
            return std::string(ok ? "Berhasil terhubung ke E-Pin" : "Gagal: kode salah, kedaluwarsa, atau server tidak terjangkau");
        });

    mcp.AddTool("self.epin.keuangan",
        "Data keuangan pengguna di E-Pin: pemasukan dan pengeluaran bulan ini, tagihan belum lunas, transaksi terakhir (rupiah).",
        PropertyList(),
        [](const PropertyList&) -> ReturnValue {
            std::string device = Settings("epin").GetString("device");
            if (device.empty()) return std::string("Belum terhubung. Minta kode dari menu Hubungkan ke EPin Portable.");
            return EpinCall("ptData", "device", device);
        });
}
