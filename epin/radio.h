// Pemutar radio online (stream MP3)
#pragma once

void RadioInit();                  // mendaftarkan perintah suara
void RadioStart(int station = -1); // -1 = stasiun terakhir
void RadioStop();
void RadioButtonClick();           // klik tombol saat radio: stop
void RadioNext();
bool RadioActive();
const char* RadioName();
const char* RadioStatus();
