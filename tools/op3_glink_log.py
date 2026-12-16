import struct,sys
d=open(sys.argv[1],'rb').read(); w=struct.unpack('<1024I',d)
print('magic %08x %08x stamp %08x'%(w[0],w[1],w[2]))
names=['vreg_state','gl_state','l22on','en','toc','rekicks','tx.tail','tx.head','tx.fifo','tx.len','rx.tail','rx.head','rx.fifo','rx.len','*txtail','*txhead','*rxtail','*rxhead']
for i,n in enumerate(names): print('%-10s %08x'%(n,w[3+i]))
b=21+16
tr=w[b:b+32]
for i in range(8):
    t=tr[4*i:4*i+4]
    if any(t): print('trace tag=%02x txtail=%03x txhead=%03x ticks=%u'%tuple(t))
rb=w[b+32:b+40]; print('readback',' '.join('%08x'%x for x in rb))
nl=w[b+40]; print('nlog',nl)
cmds={0:'VERSION',1:'VERSION_ACK',2:'OPEN',3:'CLOSE',4:'OPEN_ACK',5:'INTENT',6:'RX_DONE',9:'TX_DATA',11:'CLOSE_ACK',13:'READ_NOTIF'}
for i in range(min(nl,160)):
    a,c=w[b+41+2*i],w[b+42+2*i]; print('  %-14s p1=%d p2=0x%x'%(cmds.get(a&0xffff,a&0xffff),a>>16,c))
