/* mixer.h - volume audio lewat kontrol ALSA kernel (tanpa alsa-lib) */
#ifndef SENJA_MIXER_H
#define SENJA_MIXER_H

int mixer_open(void);                 /* pilih kartu suara terbaik; -1 bila tidak ada */
void mixer_close(void);
int mixer_card(void);
const char *mixer_card_name(void);
int mixer_get(int *vol, int *muted);  /* vol 0..100 */
int mixer_set(int vol);
int mixer_set_mute(int mute);
int mixer_init(int vol);              /* nyalakan keluaran + volume awal; kembalikan nomor kartu */

#endif
