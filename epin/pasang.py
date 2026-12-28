import json, pathlib, shutil, subprocess, sys
root = pathlib.Path(sys.argv[1])
here = pathlib.Path(__file__).parent
for f in ('epin_tool.cc', 'epin_tool.h', 'epin_game.cc', 'epin_game.h', 'game_core.cc', 'game_core.h',
          'face_core.cc', 'face_core.h', 'epin_display.cc', 'epin_display.h',
          'radio.cc', 'radio.h'):
    shutil.copy(here / f, root / 'main' / f)

# Daftar stasiun radio dicek saat build
subprocess.run([sys.executable, str(here / 'cek_radio.py'), str(root / 'main' / 'radio_stations.h')], check=True)

def sisip(path, cari, baru):
    p = root / path
    s = p.read_text()
    assert s.count(cari) >= 1, f'{path}: tidak menemukan {cari!r}'
    p.write_text(s.replace(cari, baru, 1))

sisip('main/CMakeLists.txt', '"mcp_server.cc"\n', '"mcp_server.cc"\n            "epin_tool.cc"\n            "epin_game.cc"\n            "game_core.cc"\n            "face_core.cc"\n            "epin_display.cc"\n            "radio.cc"\n')
sisip('main/CMakeLists.txt', '                        mbedtls\n', '                        mbedtls\n                        esp_http_client\n')
sisip('main/application.cc', '#include "application.h"\n', '#include "application.h"\n#include "epin_tool.h"\n')
sisip('main/application.cc', 'mcp_server.AddCommonTools();\n', 'mcp_server.AddCommonTools();\n    RegisterEpinTools();\n')

# Nama hotspot WiFi saat pengaturan awal dan nama perangkat di router: Epin
board = 'main/boards/common/wifi_board.cc'
sisip(board, 'config.ssid_prefix = "Xiaozhi";', 'config.ssid_prefix = "Epin";')
sisip(board, 'snprintf(hostname, sizeof(hostname), "%s-%02X%02X", config.ssid_prefix.c_str(), mac[4], mac[5]);',
      'snprintf(hostname, sizeof(hostname), "%s", config.ssid_prefix.c_str());')

# Nama perangkat yang dilaporkan ke server (wajib huruf kecil)
sisip('main/CMakeLists.txt', 'BOARD_NAME=\\"${BOARD_NAME}\\"', 'BOARD_NAME=\\"epin\\"')

# Komponen WiFi menambahkan akhiran -XXXX pada nama hotspot, jadi pakai salinan yang diubah
wifi = root / 'epin_wifi' / '78__esp-wifi-connect'
wifi.mkdir(parents=True)
for perintah in (['init', '-q'],
                 ['fetch', '-q', '--depth', '1', 'https://github.com/78/esp-wifi-connect.git',
                  '2b7f8926f3e357a5a52ad5cc95f39669710d63c7'],
                 ['checkout', '-q', 'FETCH_HEAD']):
    subprocess.run(['git', *perintah], cwd=wifi, check=True)
sisip('epin_wifi/78__esp-wifi-connect/wifi_configuration_ap.cc',
      'snprintf(ssid, sizeof(ssid), "%s-%02X%02X", ssid_prefix_.c_str(), mac[4], mac[5]);',
      'snprintf(ssid, sizeof(ssid), "%s", ssid_prefix_.c_str());')
sisip('main/idf_component.yml', '  78/esp-wifi-connect: ~4.0.0\n',
      '  78/esp-wifi-connect:\n    version: ~4.0.0\n    override_path: ../epin_wifi/78__esp-wifi-connect\n')

# Wajah animasi, Lompat Dino, dan Flappy Bird (hanya OLED 128x64)
papan = 'main/boards/bread-compact-esp32/esp32_bread_board.cc'
sisip(papan, '#include "display/oled_display.h"\n', '#include "display/oled_display.h"\n#include "epin_game.h"\n#include "radio.h"\n')
sisip(papan, 'display_ = new OledDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);\n',
      'auto display = new EpinDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);\n'
      '        display_ = display;\n'
      '        if (DISPLAY_HEIGHT == 64) EpinGameInit(panel_, display);\n')
# Tombol BOOT: klik dua kali = menu game; saat game aktif hanya untuk bermain
sisip(papan, 'boot_button_.OnClick([this]() {\n',
      'boot_button_.OnPressDown([]() { EpinGameButton(true); });\n'
      '        boot_button_.OnPressUp([]() { EpinGameButton(false); });\n'
      '        boot_button_.OnDoubleClick([]() { if (RadioActive()) RadioNext(); else EpinGameOpenMenu(); });\n\n'
      '        boot_button_.OnClick([this]() {\n'
      '            if (EpinGameActive()) return;\n'
      '            if (RadioActive()) { RadioButtonClick(); return; }\n')
sisip(papan, 'asr_button_.OnClick([this]() {\n',
      'asr_button_.OnClick([this]() {\n            if (EpinGameActive()) return;\n            RadioStop();\n')
sisip(papan, 'touch_button_.OnPressDown([this]() {\n',
      'touch_button_.OnPressDown([this]() {\n'
      '            if (EpinGameActive()) { EpinGameButton(true); return; }\n'
      '            RadioStop();\n')
sisip(papan, 'touch_button_.OnPressUp([this]() {\n',
      'touch_button_.OnPressUp([this]() {\n'
      '            if (EpinGameActive()) { EpinGameButton(false); return; }\n')

# Radio: menjaga speaker tetap menyala saat memutar di luar percakapan
sisip('main/audio/audio_service.h', '    void ResetDecoder();\n',
      '    void ResetDecoder();\n'
      '    void KeepOutputAlive() {\n'
      '        last_output_time_ = std::chrono::steady_clock::now();\n'
      '        if (!codec_->output_enabled()) {\n'
      '            esp_timer_stop(audio_power_timer_);\n'
      '            esp_timer_start_periodic(audio_power_timer_, AUDIO_POWER_CHECK_INTERVAL_MS * 1000);\n'
      '            codec_->EnableOutput(true);\n'
      '        }\n'
      '    }\n')

# Radio: sambungan server diputus selama radio menyala, lalu dibuat lagi
sisip('main/application.h', '    void ResetProtocol();\n',
      '    void ResetProtocol();\n    void ResumeProtocol();\n')
# Objek OTA sudah dihapus setelah aktivasi, jadi jenis protokol dibaca dari Settings
sisip('main/application.cc', 'if (ota_->HasMqttConfig()) {',
      'if (ota_ ? ota_->HasMqttConfig() : !Settings("mqtt", false).GetString("endpoint").empty()) {')
sisip('main/application.cc', '} else if (ota_->HasWebsocketConfig()) {',
      '} else if (!ota_ || ota_->HasWebsocketConfig()) {')
app = root / 'main/application.cc'
app.write_text(app.read_text() + '''
void Application::ResumeProtocol() {
    Schedule([this]() {
        if (protocol_ || !startup_completed_) return;
        InitializeProtocol();
        Board::GetInstance().GetDisplay()->SetStatus(Lang::Strings::STANDBY);
    });
}
''')

# Nama build sendiri agar OTA resmi tidak menimpa firmware ini
for board in ('bread-compact-esp32',):
    p = root / 'main/boards' / board / 'config.json'
    c = json.loads(p.read_text())
    for b in c['builds']:
        b['name'] += '-epin'
    p.write_text(json.dumps(c, indent=4))
print('Tool E-Pin terpasang')
