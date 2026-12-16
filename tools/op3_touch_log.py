import struct,sys
w=struct.unpack('<1024I',open(sys.argv[1],'rb').read())
print('magic %08x %08x stamp %08x'%(w[0],w[1],w[2]))
if w[1]!=0x3330474f: print('not OG03'); sys.exit()
print('vreg_state=%d l22on=%d en=%02x code=%d gl_state=%x n=%d'%tuple(w[3:9]))
r=w[9:9+w[8]]; i=0
while i<len(r):
    t=r[i]>>24
    if t==0xA1: print('HW: qupver=%08x qup6cbcr=%08x cfg87=%08x io49=%x io89=%x io125=%x'%tuple(r[i+1:i+7])); i+=7
    elif t==0xA2: print('page-select r=%d qup_err=%08x'%(r[i]&0xffff if r[i]&0xffff<0x8000 else (r[i]&0xffff)-0x10000, r[i+1])); i+=2
    elif t==0xA3: print('PDT read fail at %02x err=%08x'%(r[i]&0xff,r[i+1])); i+=2
    elif t==0xA4:
        e=r[i]&0xff; b=struct.pack('<II',r[i+1],r[i+2])[:6]
        print('PDT@%02x query=%02x cmd=%02x ctrl=%02x data=%02x int/ver=%02x fn=F%02X'%(e,*b)); i+=3
    elif t==0xA6:
        s=struct.pack('>III',r[i+1],r[i+2],r[i+3])[:10]
        print('PRODUCT ID: %r'%(s,)); i+=4
    elif t==0xA7:
        print('F01 DATA0(status)=%02x DATA1(irq)=%02x GPIO125_after=%x'%((r[i]>>8)&0xff, r[i]&0xff, r[i+1])); i+=2
    elif t==0xA8:
        b=struct.pack('<4I',*r[i+1:i+5])
        print('F12 QUERY@%02x: %s'%(r[i]&0xff, b.hex(' '))); i+=5
    elif t==0xA9:
        b=struct.pack('<4I',*r[i+1:i+5])
        mx,my=struct.unpack_from('<HH',b,0)
        print('F12 CTRL8@%02x (q5[1]=%02x): maxX=%d maxY=%d raw=%s'%((r[i]>>8)&0xff, r[i]&0xff, mx, my, b.hex(' '))); i+=5
    elif t==0xAA:
        print('F12 QUERY8: len=%02x mask0=%02x mask1=%02x'%((r[i]>>16)&0xff, (r[i]>>8)&0xff, r[i]&0xff)); i+=1
    elif t==0xAB:
        b=struct.pack('<4I',*r[i+1:i+5])
        print('F12 DATA@%02x: %s'%(r[i]&0xff, b.hex(' '))); i+=5
    else: print('?? %08x'%r[i]); i+=1
