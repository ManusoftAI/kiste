import zlib,struct
ims=[open(x+'.ppm','rb').read()[len(b'P6 480 480 255\n'):] for x in 'abcd']
rows=b''
for pair in ((0,1),(2,3)):
  for y in range(480): rows+=b'\0'+b'\x60\x60\x60'.join(ims[i][y*1440:(y+1)*1440] for i in pair)
  rows+=b'\0'+b'\x60'*(961*3)
ch=lambda t,d: struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
open('all2.png','wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',961,962,8,2,0,0,0))+ch(b'IDAT',zlib.compress(rows))+ch(b'IEND',b''))
