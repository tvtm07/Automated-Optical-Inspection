"""Add the ST v2.3 boot header to the tested UART firmware for NOR boot."""
from pathlib import Path
import argparse
import os
import hashlib
import json
import shutil
import struct
import subprocess
import uuid
import stat

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--firmware-dir', default='.uart_validation/full')
parser.add_argument('--output-dir', default='Binary_UART_ImageInjection')
options = parser.parse_args()
firmware = root / options.firmware_dir
package = root.parent / options.output_dir
package.mkdir(exist_ok=True)
elf = (firmware / 'uart_injection.elf').read_bytes()
raw = (firmware / 'uart_injection.bin').read_bytes()
assert elf[:5] == b'\x7fELF\x01' and elf[5] == 1, 'Expected ELF32 little-endian'
entry = struct.unpack_from('<I', elf, 0x18)[0]
section_offset = struct.unpack_from('<I', elf, 0x20)[0]
section_size, section_count, string_index = struct.unpack_from('<HHH', elf, 0x2E)
sections = [struct.unpack_from('<10I', elf, section_offset + i * section_size)
            for i in range(section_count)]
strings_section = sections[string_index]
strings = elf[strings_section[4]:strings_section[4] + strings_section[5]]
vectors = next(section for section in sections
               if strings[section[0]:].split(b'\0', 1)[0] == b'.isr_vector')
load_address = vectors[3]
assert load_address == 0x34000400, 'Unexpected vector/load address for this FSBL'
assert struct.unpack_from('<I', raw, 4)[0] == entry, 'ELF/bin entry mismatch'
assert len(raw) + 1024 <= 0x280000, 'Application would overlap Model 1 weights'
signer = Path('C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_SigningTool_CLI.exe')
signed_path = package / 'uart_injection_sign.bin'
candidate = package / ('uart_injection_sign.' + uuid.uuid4().hex + '.tmp.bin')
# Signing Tool uses narrow file APIs on Windows. Pass ASCII relative paths
# so a checkout under Vietnamese directory names works as well.
subprocess.run([str(signer), '-bin', os.path.relpath(firmware / 'uart_injection.bin', root.parent),
                '-nk', '-t', 'ssbl', '-hv', '2.3', '-la', hex(load_address),
                '-ep', hex(entry), '-align', '-s', '-o', os.path.relpath(candidate, root.parent)],
               cwd=root.parent, check=True, timeout=30)
signed = candidate.read_bytes()
payload_length = struct.unpack_from('<I', signed, 0x6C)[0]
header_length = len(signed) - payload_length
assert signed[:4] == b'STM2' and header_length == 576, 'Unsupported ST header'
# This FSBL copies the entire signed image to 0x34000000, then jumps through
# the vector table at 0x34000400. ST's -align adds 448 bytes after the header.
payload_offset = 1024
assert signed[payload_offset:payload_offset + len(raw)] == raw, 'Aligned payload mismatch'
assert struct.unpack_from('<II', signed, payload_offset) == struct.unpack_from('<II', raw)
assert struct.unpack_from('<I', signed, 0x70)[0] == entry
assert struct.unpack_from('<I', signed, 0x78)[0] == load_address
assert len(signed) <= 0x280000
# Signing Tool marks its output read-only. Allow replacement of our own
# previous generated artifact before atomically publishing the checked one.
if signed_path.exists():
    signed_path.chmod(stat.S_IREAD | stat.S_IWRITE)
candidate.replace(signed_path)
for extension in ['elf', 'bin']:
    shutil.copyfile(firmware / ('uart_injection.' + extension),
                    package / ('uart_injection.' + extension))
manifest = {'application_flash_address': '0x70100000',
            'load_address': f'0x{load_address:08X}', 'entry_point': f'0x{entry:08X}',
            'header_bytes': header_length, 'signed_size_bytes': len(signed),
            'payload_offset_bytes': payload_offset,
            'alignment_padding_bytes': payload_offset - header_length,
            'fsbl_image_copy_address': '0x34000000',
            'signed_sha256': hashlib.sha256(signed).hexdigest(),
            'payload_sha256': hashlib.sha256(raw).hexdigest()}
(package / 'manifest.json').write_text(json.dumps(manifest, indent=2), encoding='utf-8')
print('NOR package prepared and validated: ' + str(package))
