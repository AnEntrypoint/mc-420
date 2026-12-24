#include "signs.h"
static sign_t shown;
static int16_t many[SIGN_LANE];
__attribute__((export_name("kinds"))) uint32_t kinds(void) { return SIGN_KINDS; }
__attribute__((export_name("pieces"))) sign_piece_t *pieces(void) { return shown.piece; }
__attribute__((export_name("values"))) int16_t *values(void) { return many; }
__attribute__((export_name("sign"))) uint32_t sign(uint32_t kind, int32_t v, int32_t beat) { sign_of(kind, v, beat, &shown); return shown.count; }
__attribute__((export_name("ghost"))) uint32_t ghost(uint32_t kind, int32_t v, int32_t thin) { sign_ghost(kind, v, thin, &shown); return shown.count; }
__attribute__((export_name("volumes"))) uint32_t volumes(int32_t beat) { sign_volumes(&shown, many, beat); return shown.count; }
__attribute__((export_name("family"))) uint32_t family(uint32_t at) { sign_of(SIGN_PSY + at, 700, 300, &shown); return shown.count; }
__attribute__((export_name("character"))) uint32_t character(int32_t bright, int32_t lasts, int32_t moves) { sign_character(&shown, bright, lasts, moves); return shown.count; }
__attribute__((export_name("move"))) uint32_t move(int32_t place, int32_t from, int32_t written) { sign_move(many, place, from, written, &shown); return shown.count; }
