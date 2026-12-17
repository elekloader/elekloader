| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-dn1 3.0 (Digitone mk1): firmware locations as exports. A mod that
| names these instead of the addresses rebuilds for another OS version
| unchanged: each OS's port in mod.json (defsym FW_*) gives their values, and
| the linker resolves the names against the core in the build. In C, declare
| them as arrays or functions (elekloader/sdk/include/digitone-mk1/core3.h):
|   extern volatile int32_t fw_voice_pitch[];  ...  fw_voice_pitch[v] = note << 16
| The names are the Digitakt mk1's (mods/core/fw.s) where they mean the same.
| Values are OS 1.43's in the comments. Each 1.44 one was found again by the
| code that uses it, which is the same in both but for the addresses in it
| (docs/ADAPTING.md, "Firmware locations").
|
| The render (interrupt level, 1500 times a second; SRAM):
|   fw_voice_pitch   0x41391f80  each voice's pitch word, the note << 16, a long a voice
|   fw_voice_params  0x800034c4  the render's copy of each voice's sound: slot k of
|                                voice v at +18 + 158 v + 2 k, 8.8
|   fw_voice_len     0x80003f14  each voice's length left, timeline units (0: none), a long
|   fw_gate_off      0x80001f74  bit v: voice v released in the last block
|   fw_timeline      0x80004614  the render's timeline: 5,400,000 units a 16th, at any tempo
|   fw_transpose     0x80003fc4  the transposition, then each track's: +4 + 4 t
|   fw_lfo_state     0x419ea314  each voice's LFOs: LFO1 at +0x50 v, LFO2 0x28 on; the
|                                destination slot at +0x40, the modulation (8.8) at +0x44
| The note queue (mask interrupts around it):
|   fw_ev_alloc      0x400ffd7e  a note event (0x48 bytes) -> d0, 0 when the pool is empty
|   fw_ev_free       0x400ffdb4  free(event), and its p-lock list's reference
|   fw_ev_queue      0x400fff04  queue(event, time on the timeline)
|   fw_lock_alloc    0x400ffd2e  a p-lock list -> d0; no check: test fw_locks_free first
|   fw_locks_free    0x419ed230  the free p-lock lists (0: none)
|   fw_nodes_free    0x419ed234  the queue's free times (with none, queueing at a new
|                                time never returns)
| The UI (its task):
|   fw_kit           0x4138e220  -> the active kit: track t's sound slot k at
|                                +0x2c + 326 t + 2 k
|   fw_slot_ids      0x40528644  each sound slot's parameter id (0-78), a long each
|   fw_str_amp       0x401d63c3  the firmware's "Amp" (a parameter group's name)
|   fw_str_empty     0x401ddbcd  its empty string (a parameter record's +60)
|   fw_fillrect      0x400dd292  fillrect(bmp, x0, y0, x1, y1, colour): colour < 0 XOR,
|                                1 set, 0 clear
|   fw_framerect     0x400dd076  framerect(bmp, x0, y0, x1, y1, colour): an outline
|   fw_textf         0x400dde68  textf(bmp, font, x, y, maxlen, fmt, ...): ORs pixels
|   fw_font5         0x402315c8  the stock 5-pixel font
|   fw_blit          0x400de24c  blit(dst, src, x, y, centre)
|   fw_op_new        0x400e944c  operator new(size) -> d0, 0 when the heap is full
| From 3.1, for machines (ev_render_voices) and their pages:
|   fw_voices        0x80004110  the render's copy of the DSP's eight voices: 32
|                                samples a voice, Q1.31, 128 bytes a voice
|   fw_voice_track   0x80003f8c  each voice's track, a long a voice
|   fw_gate_on       0x80001f70  bit v: voice v started in the render's last block
|   fw_active_track  0x41367ce0  the active track (a long), 0-3 the synth tracks
|   fw_params        0x4018d104  the parameter records, 60 bytes an id
|   fw_uirecs        0x4136b9fc  their UI records, 84 bytes an id
| From 3.2:
|   fw_tempo         0x40241c94  the tempo x 120 (87.0 BPM: 10440), a long: the
|                                timeline moves twice this every block
|   fw_font_label    0x4022eb58  the stock pages' labels' font: capitals 4 x 5
|   fw_font_title    0x4022dc88  their title bar's: 6 pixels, upper and lower case
| From 3.3, the firmware's C library (newlib and libgcc's, so the same
| contracts), which a mod has none of:
|   fw_memcpy        0x400fb864  memcpy(dst, src, n) -> dst
|   fw_memset        0x400fb8ac  memset(p, c, n) -> p
|   fw_memchr        0x4013bfc4  memchr(p, c, n)
|   fw_strcmp        0x4013cb44  strcmp(a, b)
|   fw_strncmp       0x4013cffc  strncmp(a, b, n)
|   fw_strchr        0x4013c9d8  strchr(s, c)
|   fw_strncpy       0x4013d0ec  strncpy(dst, src, n)
|   fw_crc32         0x4010388c  zlib's crc32(crc, p, n)
|   __ashldi3        0x40136ff8  libgcc's 64-bit shift left, under its own name, so
|                                gcc's calls link with no libgcc in a mod
|   __lshrdi3        0x40136fa8  right, logical
|   __ashrdi3        0x40137048  right, arithmetic
| (a mod must not define these three: two exports of one name do not link)
| and more of the UI's:
|   fw_textbox       0x400de0b8  textbox(bmp, font, x, y, align, deco, template,
|                                fmt, ...): clears a box as wide as template,
|                                then draws fmt left (0), centred (1) or right (2)
|   fw_transport     0x4138e208  the transport, a long: 0 stopped, 1 playing, 2 paused
|   fw_pattern       0x4138e214  -> the active pattern's data: track t at +976 t
|   fw_project       0x419efde0  -> the project
| From 4.2, a starting voice's locks (ev_voice_ready) and the parameter pages:
|   fw_voice_locks   0x4009bec8  locks(voice, list, fw_voice_params): a p-lock list
|                                (+8 the count, from +0x14 {u16 slot, s16 value}
|                                8 bytes apart) into a voice, as its note starts:
|                                each slot's target, the smoother's value and its
|                                bit in fw_voice_locked. Interrupt level, the render.
|   fw_voice_locked  0x431f16b4  each voice's slots set by locks as it started,
|                                3 longs a voice (bit k & 31 of long k >> 5): its
|                                next note of the same sound loads them again
|   fw_param_uirec   0x400899c4  uirec(id) -> d0, the parameter's UI record as the
|                                pages use it (+0 bit 0: it takes no p-locks)
|   fw_card_read     0x400f5860  read(sector, bytes, buf) -> 0 or < 0: the +Drive (512-byte sectors; a task, never an interrupt)
|   fw_card_write    0x400f5a46  write(sector, bytes, buf) -> 0 or < 0
|   fw_card_erase    0x400f5778  erase(first, count) -> 0 or < 0
|   fw_card_sectors  0x400f5480  sectors() -> the card's size, -1 before it is up
|   fw_sysex_send    0x400ee354  send(buf, len, abort *, port: 2 USB, 3 DIN, 4 both) -> 1 sent; 144 bytes at a time, busy-waits on a full USB ring
| From 5.0.1:
|   fw_brain_key     0x40016fc0  Brain::key(brain, event): the stock key dispatch, where
|                                ev_key's handlers hand a key on (an event of their own:
|                                +12 the key, +16 its flags), the UI task
|   fw_sound_load    0x4001d710  load(kit, sound, track) -> 0: the kit puts a 0x146-byte
|                                sound on a track (ev_sound_load sees it); the kit is
|                                the project + 0x250 (core_pool_load does it all)
|   fw_midi_chan     0x41367d30  MIDI CONFIG's channels: track t's (0-15, a long) at
|                                [t], t 0-3 the synth tracks
| From 5.1:
|   fw_pool_sounds   0x4135d74a  the project's pool sounds, 0x146 bytes each: sound n at
|                                + 0x146 n (what a step's sound lock plays: a note
|                                event's +0x2c, CORE_EVENT_SOUND); n below core_pool_count()
|   fw_patterns      0x407fc414  the 128 patterns, live: pattern k (A01 is 0) at
|                                + 0x1611d k; fw_pattern points at one of them

        .macro  FW name, value
        .globl  \name
        .set    \name, \value
        .endm

        FW      fw_voice_pitch, VOICE_PITCH
        FW      fw_voice_params, FW_VOICE_PARAMS
        FW      fw_voice_len, FW_VOICE_LEN
        FW      fw_gate_off, FW_GATE_OFF
        FW      fw_timeline, FW_TIMELINE
        FW      fw_transpose, FW_TRANSPOSE
        FW      fw_lfo_state, FW_LFO_STATE
        FW      fw_ev_alloc, FW_EV_ALLOC
        FW      fw_ev_free, FW_EV_FREE
        FW      fw_ev_queue, FW_EV_QUEUE
        FW      fw_lock_alloc, FW_LOCK_ALLOC
        FW      fw_locks_free, FW_LOCKS_FREE
        FW      fw_nodes_free, FW_NODES_FREE
        FW      fw_kit, FW_KIT
        FW      fw_slot_ids, FW_SLOT_IDS
        FW      fw_str_amp, FW_STR_AMP
        FW      fw_str_empty, FW_STR_EMPTY
        FW      fw_fillrect, FILLRECT
        FW      fw_framerect, FRAMERECT
        FW      fw_textf, TEXTF
        FW      fw_font5, FONT5
        FW      fw_blit, FW_BLIT
        FW      fw_op_new, OP_NEW
        FW      fw_voices, FW_VOICES
        FW      fw_voice_track, FW_VOICE_TRACK
        FW      fw_gate_on, FW_GATE_ON
        FW      fw_active_track, FW_ACTIVE_TRACK
        FW      fw_params, PARAMS
        FW      fw_uirecs, UIRECS
        FW      fw_tempo, FW_TEMPO
        FW      fw_font_label, FONT_LABEL
        FW      fw_font_title, FONT_TITLE
        FW      fw_memcpy, MEMCPY
        FW      fw_memset, FW_MEMSET
        FW      fw_memchr, FW_MEMCHR
        FW      fw_strcmp, FW_STRCMP
        FW      fw_strncmp, FW_STRNCMP
        FW      fw_strchr, FW_STRCHR
        FW      fw_strncpy, FW_STRNCPY
        FW      fw_crc32, FW_CRC32
        FW      __ashldi3, FW_ASHLDI3
        FW      __lshrdi3, FW_LSHRDI3
        FW      __ashrdi3, FW_ASHRDI3
        FW      fw_textbox, FW_TEXTBOX
        FW      fw_transport, FW_TRANSPORT
        FW      fw_pattern, FW_PATTERN
        FW      fw_project, FW_PROJECT
        FW      fw_voice_locks, FW_VOICE_LOCKS
        FW      fw_voice_locked, FW_VOICE_LOCKED
        FW      fw_param_uirec, FW_PARAM_UIREC
        FW      fw_card_read, FW_CARD_READ
        FW      fw_card_write, FW_CARD_WRITE
        FW      fw_card_erase, FW_CARD_ERASE
        FW      fw_card_sectors, FW_CARD_SECTORS
        FW      fw_sysex_send, FW_SYSEX_SEND
        FW      fw_brain_key, KEYDISP
        FW      fw_sound_load, SOUND_LOAD
        FW      fw_midi_chan, FW_MIDI_CHAN
        FW      fw_pool_sounds, POOL_SOUNDS
        FW      fw_patterns, PATTERNS
