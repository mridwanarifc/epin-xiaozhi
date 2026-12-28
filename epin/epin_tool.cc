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
            while (out.size() < 12288 && (n = esp_http_client_read(client, buf, sizeof(buf))) > 0) out.append(buf, n);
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

static std::string EpinCmd(const char* cmd, const PropertyList& p, std::initializer_list<const char*> fields) {
    std::string device = Settings("epin").GetString("device");
    if (device.empty()) return "Belum terhubung. Minta kode dari menu Hubungkan ke EPin Portable.";
    cJSON* req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "action", "ptCmd");
    cJSON_AddStringToObject(req, "device", device.c_str());
    cJSON_AddStringToObject(req, "cmd", cmd);
    cJSON* args = cJSON_AddObjectToObject(req, "args");
    for (const char* f : fields) {
        const std::string& v = p[f].value<std::string>();
        if (!v.empty()) cJSON_AddStringToObject(args, f, v.c_str());
    }
    char* text = cJSON_PrintUnformatted(req);
    std::string res = EpinPost(text);
    cJSON_free(text);
    cJSON_Delete(req);
    // Jawaban kosong belum tentu gagal: server bisa sudah menyimpan sebelum sambungan putus
    return res.empty() ? "{\"status\":\"error\",\"message\":\"Tidak ada jawaban dari server. Data mungkin sudah tersimpan, periksa dulu dengan epin.lihat sebelum mengulang.\"}" : res;
}

// Isian opsional: boleh dikosongkan oleh asisten
static Property Opsi(const char* name) { return Property(name, kPropertyTypeString, std::string("")); }

// Isian dimasukkan satu per satu: daftar {..} sekaligus melampaui batas stack 1536 byte saat build
static __attribute__((noinline)) PropertyList Isian(std::initializer_list<const char*> wajib,
                                                   std::initializer_list<const char*> opsi) {
    PropertyList list;
    for (const char* n : wajib) list.AddProperty(Property(n, kPropertyTypeString));
    for (const char* n : opsi) list.AddProperty(Opsi(n));
    return list;
}

__attribute__((noinline)) void RegisterEpinTools() {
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

    mcp.AddTool("self.epin.lihat",
        "Membaca data E-Pin. jenis: ringkasan (total bulanan, per kategori, saldo), transaksi (cari; hasil berisi id), "
        "dompet, kategori, anggaran, tabungan, tagihan, rutin, tugas, catatan, agenda, kesehatan, obat, pengingat, berita. "
        "Saringan opsional: bulan (YYYY-MM), tanggal (YYYY-MM-DD, 'hari ini', 'kemarin'), tipe, kategori, dompet, nominal, kata.",
        Isian({"jenis"},
              {"bulan", "tanggal", "tipe", "kategori", "dompet", "nominal", "kata"}),
        [](const PropertyList& p) -> ReturnValue {
            return EpinCmd("lihat", p, {"jenis", "bulan", "tanggal", "tipe", "kategori", "dompet", "nominal", "kata"});
        });

    mcp.AddTool("self.epin.transaksi",
        "Mencatat, mengubah, atau menghapus pemasukan, pengeluaran, dan transfer. aksi: tambah, ubah, hapus. "
        "tambah butuh tipe (Pemasukan/Pengeluaran/Transfer), nominal (angka rupiah, mis. 25000), dompet (transfer juga dompet_tujuan). "
        "Tanyakan dompet jika pengguna tidak menyebutnya, jangan menebak. ubah dan hapus butuh id dari self.epin.lihat jenis=transaksi; "
        "isi hanya yang diubah. rutin='true' agar berulang tiap bulan. "
        "Jika jawaban perlu_konfirmasi, tanyakan dulu ke pengguna, baru panggil lagi dengan konfirmasi.",
        Isian({"aksi"},
              {"id", "tipe", "nominal", "kategori", "dompet", "dompet_tujuan", "tanggal", "catatan", "rutin", "konfirmasi", "ulang"}),
        [](const PropertyList& p) -> ReturnValue {
            return EpinCmd("transaksi", p, {"aksi", "id", "tipe", "nominal", "kategori", "dompet", "dompet_tujuan",
                                            "tanggal", "catatan", "rutin", "konfirmasi", "ulang"});
        });

    mcp.AddTool("self.epin.kelola",
        "Mengelola keuangan E-Pin. jenis dan aksi: dompet (tambah, ubah, hapus), kategori (tambah, ubah, hapus), "
        "anggaran (tambah, ubah, hapus), tabungan (tambah, ubah, hapus, nabung), tagihan (tambah, ubah, hapus, bayar, batal_bayar), "
        "rutin (tambah, ubah, hapus). data adalah teks JSON berisi yang diperlukan: id, nama, nama_baru, nominal, kategori, "
        "batas (anggaran), target, tanggal dan deskripsi (tabungan), dompet, hari (tanggal jatuh tempo 1-31), bulan (YYYY-MM), "
        "tipe, catat (false jika bayar tanpa mencatat pengeluaran). "
        "Jika jawaban perlu_konfirmasi, tanyakan dulu ke pengguna, baru panggil lagi dengan konfirmasi.",
        Isian({"jenis", "aksi"},
              {"data", "konfirmasi"}),
        [](const PropertyList& p) -> ReturnValue {
            return EpinCmd("kelola", p, {"jenis", "aksi", "data", "konfirmasi"});
        });

    mcp.AddTool("self.epin.harian",
        "Mengelola menu Harian E-Pin. jenis dan aksi: tugas (tambah, ubah, hapus, selesai, batal_selesai), "
        "catatan (tambah, ubah, hapus), agenda (tambah, ubah, hapus), pengingat pajak/SIM (tambah, ubah, hapus, diperpanjang), "
        "kesehatan (simpan), obat (tambah, minum, hapus). data adalah teks JSON: id, teks, teks_baru, nama, nama_baru, "
        "tanggal (YYYY-MM-DD), jam, macam (Pajak STNK, SIM A, SIM C, Paspor, PBB, Ganti plat 5 tahunan, Lainnya), "
        "air (jumlah gelas tambahan), tidur (jam), olahraga (menit), berat (kg), tinggi (cm). "
        "Jika jawaban perlu_konfirmasi, tanyakan dulu ke pengguna, baru panggil lagi dengan konfirmasi.",
        Isian({"jenis", "aksi"},
              {"data", "konfirmasi"}),
        [](const PropertyList& p) -> ReturnValue {
            return EpinCmd("harian", p, {"jenis", "aksi", "data", "konfirmasi"});
        });
}
