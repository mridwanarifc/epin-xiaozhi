import json, pathlib, shutil, sys
root = pathlib.Path(sys.argv[1])
here = pathlib.Path(__file__).parent
for f in ('epin_tool.cc', 'epin_tool.h'):
    shutil.copy(here / f, root / 'main' / f)

def sisip(path, cari, baru):
    p = root / path
    s = p.read_text()
    assert s.count(cari) >= 1, f'{path}: tidak menemukan {cari!r}'
    p.write_text(s.replace(cari, baru, 1))

sisip('main/CMakeLists.txt', '"mcp_server.cc"\n', '"mcp_server.cc"\n            "epin_tool.cc"\n')
sisip('main/CMakeLists.txt', '                        mbedtls\n', '                        mbedtls\n                        esp_http_client\n')
sisip('main/application.cc', '#include "application.h"\n', '#include "application.h"\n#include "epin_tool.h"\n')
sisip('main/application.cc', 'mcp_server.AddCommonTools();\n', 'mcp_server.AddCommonTools();\n    RegisterEpinTools();\n')

# Nama sendiri agar OTA resmi tidak menimpa firmware ini
for board in ('bread-compact-esp32',):
    p = root / 'main/boards' / board / 'config.json'
    c = json.loads(p.read_text())
    for b in c['builds']:
        b['name'] += '-epin'
    p.write_text(json.dumps(c, indent=4))
print('Tool E-Pin terpasang')

