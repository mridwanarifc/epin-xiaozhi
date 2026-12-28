#!/usr/bin/env python3
"""Cek stasiun radio dan tulis radio_stations.h.

Pakai: python3 cek_radio.py [keluaran.h]
Perangkat hanya sanggup MP3 lewat http biasa (TLS terlalu boros RAM).
"""
import json, os, pathlib, re, sys, urllib.parse, urllib.request
from concurrent.futures import ThreadPoolExecutor

MAKS = 12
AGEN = 'EpinRadio/1.0'
DIREKTORI = [f'https://{h}.api.radio-browser.info' for h in ('de1', 'de2', 'fi1', 'all')]
here = pathlib.Path(__file__).parent


class HanyaHttp(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.lower().startswith('http://'):
            return None
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def bisa_diputar(url):
    if not url.lower().startswith('http://') or len(url) > 200:
        return False
    try:
        req = urllib.request.Request(url, headers={'User-Agent': AGEN})
        with urllib.request.build_opener(HanyaHttp).open(req, timeout=8) as r:
            jenis = r.headers.get('Content-Type', '').split(';')[0].strip().lower()
            bitrate = re.match(r'\d+', r.headers.get('icy-br', '') or '')
            if r.status != 200 or jenis not in ('audio/mpeg', 'audio/mp3'):
                return False
            if bitrate and int(bitrate.group()) > 160:
                return False
            return len(r.read(8192)) == 8192
    except Exception:
        return False


def nama_bersih(nama):
    nama = re.sub(r'[^A-Z0-9 .&-]', ' ', nama.upper())
    return ' '.join(nama.split())[:24].strip()


def pilihan():
    hasil = []
    for baris in (here / 'radio.txt').read_text(encoding='utf-8').splitlines():
        if baris.strip() and not baris.startswith('#') and '|' in baris:
            nama, url = baris.split('|', 1)
            hasil.append((nama.strip(), url.strip()))
    return hasil


def dari_direktori():
    q = urllib.parse.urlencode({'countrycode': 'ID', 'codec': 'MP3', 'hidebroken': 'true',
                                'order': 'clickcount', 'reverse': 'true', 'limit': 80})
    for host in DIREKTORI:
        try:
            req = urllib.request.Request(f'{host}/json/stations/search?{q}', headers={'User-Agent': AGEN})
            with urllib.request.urlopen(req, timeout=20) as r:
                return [(s.get('name', ''), (s.get('url_resolved') or s.get('url') or '').strip())
                        for s in json.load(r)]
        except Exception as e:
            print(f'Direktori {host} gagal: {e}')
    return []


def saring(calon):
    with ThreadPoolExecutor(8) as pool:
        hidup = list(pool.map(lambda c: bisa_diputar(c[1]), calon))
    return [c for c, ok in zip(calon, hidup) if ok]


def c_string(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('?', '\\?') + '"'


def buat(keluaran):
    utama = pilihan()
    hasil, nama_ada, url_ada = [], set(), set()
    for nama, url in saring(utama) + saring(dari_direktori()):
        n = nama_bersih(nama)
        if n and n not in nama_ada and url not in url_ada and len(hasil) < MAKS:
            hasil.append((n, url))
            nama_ada.add(n)
            url_ada.add(url)

    lolos = bool(hasil)
    if not lolos:
        # Tetap bisa di-build; daftar ini BELUM terbukti hidup
        hasil = [(nama_bersih(n), u) for n, u in utama[:MAKS]]
    judul = (f'{len(hasil)} stasiun lolos cek' if lolos
             else 'PERINGATAN: tidak ada stasiun yang lolos cek, memakai radio.txt apa adanya')
    daftar = '\n'.join(f'- {n}: {u}' for n, u in hasil)
    print(judul, daftar, sep='\n')
    if os.environ.get('GITHUB_STEP_SUMMARY'):
        with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as f:
            f.write(f'### Radio: {judul}\n\n{daftar}\n')

    baris = ''.join(f'    {{{c_string(n)}, {c_string(u)}}},\n' for n, u in hasil)
    pathlib.Path(keluaran).write_text(
        '// Dibuat otomatis oleh cek_radio.py\n#pragma once\n\n'
        'struct RadioStation {\n    const char* name;\n    const char* url;\n};\n\n'
        f'static const RadioStation kRadioStations[] = {{\n{baris}}};\n', encoding='utf-8')


if __name__ == '__main__':
    buat(sys.argv[1] if len(sys.argv) > 1 else 'radio_stations.h')
