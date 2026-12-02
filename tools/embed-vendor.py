import sys
from pathlib import Path
source, target = map(Path, sys.argv[1:3])
symbol = sys.argv[3] if len(sys.argv) > 3 else 'desktop_oui'
data = source.read_bytes()
target.parent.mkdir(parents=True, exist_ok=True)
with target.open('w', encoding='ascii', newline='\n') as output:
    output.write(f'#include <stddef.h>\nconst unsigned char {symbol}[]={{\n')
    for at in range(0, len(data), 32):
        output.write(','.join(str(x) for x in data[at:at+32])+',\n')
    output.write(f'}};\nconst size_t {symbol}_size=sizeof({symbol});\n')
