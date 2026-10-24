"""Generate bounded-profile C field constants from the original schema and isolated policy extension."""
from pathlib import Path
import re
p=Path(__file__).resolve().parents[1]
text=(p/'reference/schema_orig.proto').read_text()
text=re.sub(r'//[^\n]*','',text)
lines=['/* Generated from reference/schema_orig.proto and contracts/mcu_policy.proto; do not edit. */','#ifndef FW_PROTO_FIELDS_H','#define FW_PROTO_FIELDS_H']
for message in ('Config','ConfigAck','Data_2','InferResult'):
    body=re.search(r'message\s+'+message+r'\s*\{([^}]+)\}',text,re.S).group(1)
    for kind,name,number in re.findall(r'\b(\w+)\s+(\w+)\s*=\s*(\d+)\s*;',body):
        lines.append(f'#define PB_{message.upper()}_{name.upper()} {number}u')
extension=(p/'contracts/mcu_policy.proto').read_text()
extension=re.sub(r'//[^\n]*','',extension)
for message in ('McuPolicy','Config','ConfigAck'):
    body=re.search(r'message\s+'+message+r'\s*\{([^}]+)\}',extension,re.S).group(1)
    for kind,name,number in re.findall(r'\b(\w+)\s+(\w+)\s*=\s*(\d+)\s*;',body):
        define=f'#define PB_{message.upper()}_{name.upper()} {number}u'
        if define not in lines: lines.append(define)
lines.append('#endif')
(p/'include/fw_proto_fields.h').write_text('\n'.join(lines)+'\n')
