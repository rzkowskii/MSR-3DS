"""Build MSRA and MSRS streams for the 3DS software mixer."""
import array, os, struct, sys
import audio_extract as AX  # noqa: E402

MSA_MAGIC, MSS_MAGIC, VERSION = b'MSRA', b'MSRS', 1
CODEC_PCM16, CODEC_ADX = 0, 1
LOOP_NONE = 0xffffffff
HEADER = 64
ENTRY = 32
ENGINE_MAX = 8
# Programs that differ between the seven car banks (qa/AUDIO.md "Car banks").  The idle->redline ORDER of
# these six is an inference from list order; the game's own rpm->sample law is not decoded.
ENGINE_PROGRAMS = [0, 2, 3, 5, 8, 11]
CAR_BANKS = ['TVR', 'MGF', 'MX5', 'RX7', 'MEGANE', 'BARCHETTA', 'ALFASPIDER']
# Retail frontend music list (MSR.BIN 0x8c10a075 = tracks 27..29, track table 0x8c118828: TOKYO.AFS ids 9, 10, 11), in play
# order. Evidence: lanes/audio-assets-20261203/FRONTEND-MUSIC.md. Kept at the pack root, not under audio/, so the per-circuit
# audio copies do not carry 20 MB each.
FRONTEND_MUSIC = [('tokyo', 9), ('tokyo', 10), ('tokyo', 11)]
FRONTEND_MUSIC_DIR = 'frontend_music'
SMPB_RATE = 44100   # assumed AICA native rate; not stored in the bank (qa/AUDIO.md section 3)

def engine_bank_for_car(disc, car_id):
    from prepare_car_params import car_sections, load_cars

    _, car = car_sections(load_cars(os.path.join(disc, 'FRONTEND', 'CARS.INI')), car_id)
    soundsets = [value for key, value in car if key == 'SoundSet']
    if len(soundsets) != 1:
        raise ValueError('expected one SoundSet for %s' % car_id)
    bank = soundsets[0].upper().replace('_', '')
    if bank not in CAR_BANKS:
        raise ValueError('unknown SoundSet %r for %s' % (soundsets[0], car_id))
    return bank


def _le16(a):
    a = array.array('h', a)
    if sys.byteorder == 'big':
        a.byteswap()
    return a.tobytes()

# ---------------------------------------------------------------- music (.msa)

def music_from_adx(adx, codec='adx', loop_start=None):
    """ADX file bytes -> .msa bytes.  codec 'adx' copies the frames; 'pcm16' stores decoded interleaved PCM16."""
    h = AX.adx_header(adx)
    if h['enc'] != 3 or h['bits'] != 4 or h['block'] != 18 or h['ch'] not in (1, 2):
        raise ValueError('unsupported ADX variant %r' % h)
    ch, total = h['ch'], h['samples']
    if loop_start is not None and not 0 <= loop_start < total:
        raise ValueError('loop start outside the track')
    if codec == 'adx':
        size = ((total + 31) // 32) * ch * 18
        data = adx[h['data_off']:h['data_off'] + size]
        if len(data) != size:
            raise ValueError('ADX payload truncated')
        cid = CODEC_ADX
    elif codec == 'pcm16':
        _, chans = AX.adx_decode(adx)
        inter = array.array('h', bytes(2 * total * ch))
        for i, c in enumerate(chans):
            inter[i::ch] = c
        data = _le16(inter); cid = CODEC_PCM16
    else:
        raise ValueError('codec must be adx or pcm16')
    hdr = bytearray(HEADER)
    hdr[0:4] = MSA_MAGIC
    struct.pack_into('<HHIHHIIII', hdr, 4, VERSION, cid, h['rate'], ch, h['highpass'], total, HEADER, len(data),
                     LOOP_NONE if loop_start is None else loop_start)
    return bytes(hdr) + data

# ---------------------------------------------------------------- SFX / engine bank (.mss)

def bank_from_smpb(smpb, engine_programs=()):
    """SMPB v2 bank bytes -> .mss bytes: every non-empty layer as mono PCM16, 16-byte aligned."""
    layers = AX.smpb_layers(smpb)
    if len(layers) > 0xffff:
        raise ValueError('too many layers')
    doff = HEADER + ENTRY * len(layers)
    doff = (doff + 15) & ~15
    entries = bytearray(); data = bytearray()
    for L in layers:
        pcm = _le16(AX.smpb_decode(smpb, L))
        off = len(data)
        data += pcm
        while len(data) % 16:
            data.append(0)
        flags = int(L['loop'])
        e = bytearray(ENTRY)
        struct.pack_into('<HBBIIIIBB', e, 0, L['prog'], L['layer'], flags, SMPB_RATE, off, L['n'],
                         L['loop_start'], L['root'], L['fmt'])
        entries += e
    eng = []
    for p in engine_programs:
        i = next((i for i, L in enumerate(layers) if L['prog'] == p), None)
        if i is not None and len(eng) < ENGINE_MAX:
            eng.append(i)
    hdr = bytearray(HEADER)
    hdr[0:4] = MSS_MAGIC
    struct.pack_into('<HHIII', hdr, 4, VERSION, len(layers), doff, len(data), len(eng))
    for k, i in enumerate(eng):
        struct.pack_into('<H', hdr, 20 + 2 * k, i)
    out = bytes(hdr) + bytes(entries)
    out += bytes(doff - len(out))
    return out + bytes(data)

# ---------------------------------------------------------------- resampler (same law as audio_codec.c)

def settings_text(enable=True, master=80, music=100, sfx=100, ndsp=True):
    return ('# MSR 3DS audio settings (0..100).  The console build (make HW=1) is audible by default: master 80, NDSP on;\n'
            '# the in-game Sound toggle is the player mute.  Automated runs (render_test.txt, QA autopilot), the emulator\n'
            '# build (no AUDIO_ALLOW_SOUND) and the host harness stay muted by code, whatever this file says.\n'
            '# ndsp_output=0 keeps the NULL sink (no DSP output path at all).\n'
            'enabled=%d\nmaster_volume=%d\nmusic_volume=%d\nsfx_volume=%d\nndsp_output=%d\n'
            % (1 if enable else 0, master if enable else 0, music, sfx, 1 if ndsp else 0))
