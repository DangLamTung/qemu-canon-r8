# Dump every data object (name -> size, bytes with relocated words resolved to symbol/string) from .o files
import sys,glob
from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection
def load(paths):
    res={}
    for p in paths:
        f=ELFFile(open(p,'rb'))
        secs=[s for s in f.iter_sections()]
        st=f.get_section_by_name('.symtab')
        syms=list(st.iter_symbols())
        relocs={}
        for s in secs:
            if isinstance(s,RelocationSection):
                tgt=secs[s['sh_info']]
                for r in s.iter_relocations():
                    relocs.setdefault(tgt.name,{})[r['r_offset']]=r
        bysec={}
        for sy in syms:
            if sy['st_info']['type'] in('STT_OBJECT','STT_FUNC') and isinstance(sy['st_shndx'],int):
                bysec.setdefault(sy['st_shndx'],[]).append((sy['st_value']&~1,sy['st_size'],sy.name.split('.')[0]))
        def target(r,secdata_word):
            sym=syms[r['r_info_sym']]
            if sym['st_info']['type']=='STT_SECTION':
                sec=secs[sym['st_shndx']]
                off=secdata_word
                for (sv,sz,nm) in bysec.get(sym['st_shndx'],[]):
                    if sv<=off<sv+max(sz,1): return 'SYM:'+nm+('+%d'%(off-sv) if off-sv else '')
                d=sec.data()
                if sec.name.startswith('.rodata') and b'\0' in d[off:]:
                    return 'STR:'+d[off:d.index(b'\0',off)].decode('latin1')
                return 'SEC:%s+%d'%(sec.name,off)
            return 'SYM:'+sym.name+('+%d'%secdata_word if secdata_word else '')
        for sym in syms:
            if sym['st_info']['type']!='STT_OBJECT' or sym['st_shndx'] in('SHN_UNDEF','SHN_COMMON','SHN_ABS'): continue
            sec=secs[sym['st_shndx']]; v=sym['st_value']; n=sym['st_size']
            if sec['sh_type']=='SHT_NOBITS':
                key=sym.name.split('.')[0]
                while key in res: key+="'"
                res[key]=('bss',n); continue
            d=sec.data()[v:v+n]; rl=relocs.get(sec.name,{})
            words=[]
            for o in range(0,n,4):
                w=int.from_bytes(d[o:o+4].ljust(4,b'\0'),'little')
                if v+o in rl: words.append(target(rl[v+o],w))
                else: words.append('%08x'%w)
            key=sym.name.split('.')[0]
            while key in res: key+="'" 
            res[key]=(sec.name.split('.')[1] if '.' in sec.name[1:] else sec.name,n,tuple(words))
    return res
a=load(sys.argv[1].split(',')); b=load(sys.argv[2].split(','))
diff=0
for k in sorted(set(a)|set(b)):
    if k.startswith('__module') : pass
    if a.get(k)!=b.get(k):
        diff+=1; print('DIFF',k, str(a.get(k))[:150],'|',str(b.get(k))[:150])
print('objects old',len(a),'new',len(b),'diffs',diff)
