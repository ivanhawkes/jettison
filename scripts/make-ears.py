#!/usr/bin/env python3
# Rebuilds assets/audio/ears.bin, what a head and its ears make of a sound from each side, for whoever
# listens with headphones (docs/audio.md, "Headphones"), from the archive of the SADIE II database's
# subject D1, a Neumann KU100 dummy head. Its terms, and what is changed of it here, are in
# assets/audio/ears-Apache-2.0.txt. The archive is read and never unpacked:
#
#   curl -L -o D1.zip 'https://zenodo.org/records/12092466/files/D1.zip?download=1'
#   python3 -I scripts/make-ears.py D1.zip
#
# The file is what Acoustics::Ears reads: for each elevation from -90 degrees, and for each azimuth from
# straight ahead round by the left, how late the left ear hears a sound and the taps of its filter, 16-bit
# little-endian numbers. The right ear's are those of the mirrored side.
import hashlib, os, sys, zipfile

import numpy as np

MD5 = '468f0fce29c2f5880627c571b73e64c3'
FOLDER = 'D1/D1_HRIR_WAV/48K_24bit/'
RATE = 48000

# As Acoustics::Ears has them. 64 taps are within 0.3 dB of the measured 512, rms by thirds of an octave,
# and 1.2 at most.
TAPS = 64
AZIMUTHS = 72
ELEVATIONS = 13
TAP_SCALE = 2 ** 14
DELAY_SCALE = 2 ** 9
MOST_DELAY = 40

# The taps at the end that are faded out, the length of the transforms, and how finely, and under what
# pitch, two ears' times are told apart: over it the waves are shorter than the head.
FADED = 16
LENGTH = 2048
FINER = 8
TIMED_UNDER_HERTZ = 8000

def read_wav(data):
    """A 24-bit stereo WAV at RATE, as an array of frames by two channels."""
    assert data[:4] == b'RIFF' and data[8:12] == b'WAVE'
    at = 12
    chunks = {}
    while at + 8 <= len(data):
        size = int.from_bytes(data[at + 4:at + 8], 'little')
        chunks[data[at:at + 4]] = data[at + 8:at + 8 + size]
        at += 8 + size + size % 2
    form = chunks[b'fmt ']
    assert [int.from_bytes(form[a:b], 'little') for a, b in ((2, 4), (4, 8), (14, 16))] == [2, RATE, 24]
    raw = np.frombuffer(chunks[b'data'], np.uint8).reshape(-1, 3).astype(np.int32)
    whole = raw[:, 0] | raw[:, 1] << 8 | (raw[:, 2] ^ 0x80) - 0x80 << 16
    return whole.reshape(-1, 2) / 2 ** 23

def minimum_phase(magnitude):
    """The shortest filter of a magnitude, which starts at once."""
    cepstrum = np.fft.irfft(np.log(magnitude))
    cepstrum[1:LENGTH // 2] *= 2
    cepstrum[LENGTH // 2 + 1:] = 0
    return np.fft.irfft(np.exp(np.fft.rfft(cepstrum)))

def delay_of(response, magnitude):
    """When a response comes: where it is most like its own shortest filter, in frames."""
    alike = np.fft.rfft(response, LENGTH) * np.conj(np.fft.rfft(minimum_phase(magnitude)))
    alike[TIMED_UNDER_HERTZ * LENGTH // RATE:] = 0
    return np.argmax(np.fft.irfft(alike, LENGTH * FINER)[:len(response) * FINER]) / FINER

def main(archive):
    with open(archive, 'rb') as file:
        if hashlib.file_digest(file, 'md5').hexdigest() != MD5:
            sys.exit(f'{archive} is not the D1.zip this was made for')
    delays = np.zeros((ELEVATIONS, AZIMUTHS))
    magnitudes = np.zeros((ELEVATIONS, AZIMUTHS, LENGTH // 2 + 1))
    weights = np.zeros((ELEVATIONS, AZIMUTHS))
    with zipfile.ZipFile(archive) as files:
        def measured(azimuth, elevation, ear):
            name = f'azi_{azimuth:.1f}_ele_{elevation:.1f}'.replace('.', ',')
            response = read_wav(files.read(f'{FOLDER}{name}.wav'))[:, ear]
            return response, np.abs(np.fft.rfft(response, LENGTH)) + 1e-6

        for row in range(ELEVATIONS):
            elevation = -90 + row * 180 // (ELEVATIONS - 1)
            pole = abs(elevation) == 90
            edges = np.radians(np.clip([elevation - 7.5, elevation + 7.5], -90, 90))
            for column in range(AZIMUTHS):
                # Straight up and down have no azimuth, and the head's two sides are made one.
                azimuth = 0 if pole else column * 360 // AZIMUTHS
                ears = [measured(azimuth, elevation, 0), measured(-azimuth % 360, elevation, 1)]
                magnitudes[row, column] = np.sqrt(ears[0][1] * ears[1][1])
                delays[row, column] = np.mean([delay_of(*ear) for ear in ears])
                weights[row, column] = np.diff(np.sin(edges))[0]

    # As loud, over all sides together, as the sound itself; and the nearest ear a frame late, so that a
    # time between two frames is read by those on both sides of it.
    power = np.average(np.mean(magnitudes ** 2, axis=2), weights=weights)
    delays += 1 - delays.min()
    assert delays.max() <= MOST_DELAY
    fade = np.ones(TAPS)
    fade[-FADED:] = np.cos(np.linspace(0, np.pi / 2, FADED + 1)[1:]) ** 2
    numbers = np.zeros((ELEVATIONS, AZIMUTHS, 1 + TAPS))
    numbers[:, :, 0] = delays * DELAY_SCALE
    for row in range(ELEVATIONS):
        for column in range(AZIMUTHS):
            taps = minimum_phase(magnitudes[row, column] / np.sqrt(power))[:TAPS] * fade
            numbers[row, column, 1:] = taps * TAP_SCALE
    numbers = np.round(numbers)
    assert np.abs(numbers).max() < 2 ** 15
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'audio', 'ears.bin')
    with open(out, 'wb') as file:
        file.write(numbers.astype('<i2').tobytes())
    print(f'{os.path.normpath(out)}: {os.path.getsize(out)} bytes, {delays.max():.1f} frames at most')

if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('make-ears.py <D1.zip>')
    main(sys.argv[1])
