"""Read the published Delphi form resources as data. No target code is executed."""
import ctypes as c
from ctypes import wintypes as w
import struct
import math
from pathlib import Path

class Dfm:
    def __init__(self,data):
        self.b=data
        self.i=4

    def take(self,n):
        if n<0 or self.i+n>len(self.b):
            raise ValueError("truncated Delphi form")
        self.i+=n
        return self.b[self.i-n:self.i]

    def byte(self):
        return self.take(1)[0]

    def integer(self,n):
        return int.from_bytes(self.take(n),"little",signed=True)

    def short(self):
        return self.take(self.byte()).decode("cp1252","replace")

    def value(self):
        k=self.byte()
        if k in (2,3,4,19):return self.integer({2:1,3:2,4:4,19:8}[k])
        if k in (6,7):return self.short()
        if k in (12,18,20):
            n=self.integer(4)
            return self.take(n*(2 if k==18 else 1)).decode({12:"cp1252",18:"utf-16le",20:"utf8"}[k],"replace")
        if k in (8,9):return k==9
        if k in (0,13):return None
        if k==10:self.take(self.integer(4));return None
        if k==5:
            # vaExtended stores an explicit integer bit and a biased 15-bit exponent.
            sig,word=struct.unpack("<QH",self.take(10))
            exponent=word&0x7fff
            if exponent==0x7fff:return "NaN" if sig&((1<<63)-1) else ("−∞" if word>>15 else "∞")
            try:return math.ldexp(-sig if word>>15 else sig,max(1,exponent)-16383-63)
            except OverflowError:return ("−" if word>>15 else "")+f"{sig} × 2^{exponent-16383-63}"
        if k in (15,16,17,21):
            fmt={15:"f",16:"q",17:"d",21:"d"}[k]
            return struct.unpack("<"+fmt,self.take(struct.calcsize(fmt)))[0]
        if k==11:
            r=[]
            while self.b[self.i]:r.append(self.short())
            self.byte();return r
        if k==1:
            r=[]
            while self.b[self.i]:r.append(self.value())
            self.byte();return r
        if k==14:
            r=[]
            while self.b[self.i]:
                if self.b[self.i]!=1:self.value()
                if self.byte()!=1:raise ValueError("collection")
                r.append(self.properties())
            self.byte();return r
        raise ValueError(f"unknown DFM value {k} at {self.i}")

    def properties(self):
        props={}
        while key:=self.short():props[key]=self.value()
        return props

    def node(self):
        if self.b[self.i]&0xf0==0xf0:
            flags=self.byte()
            if flags&2:self.value()
        cls,name=self.short(),self.short()
        props=self.properties()
        children=[]
        while self.b[self.i]:children.append(self.node())
        self.byte()
        return cls,name,props,children

def forms(executable):
    kernel=c.WinDLL("kernel32",use_last_error=True)
    def fn(name,types,out):
        f=getattr(kernel,name);f.argtypes=types;f.restype=out;return f
    ptr=c.c_void_p
    load=fn("LoadLibraryExW",[w.LPCWSTR,ptr,w.DWORD],ptr)
    enum_cb=c.WINFUNCTYPE(w.BOOL,ptr,ptr,ptr,w.LPARAM)
    enum=fn("EnumResourceNamesW",[ptr,ptr,enum_cb,w.LPARAM],w.BOOL)
    find=fn("FindResourceW",[ptr,ptr,ptr],ptr)
    size=fn("SizeofResource",[ptr,ptr],w.DWORD)
    read=fn("LoadResource",[ptr,ptr],ptr)
    lock=fn("LockResource",[ptr],ptr)
    free=fn("FreeLibrary",[ptr],w.BOOL)
    mod=load(str(Path(executable).resolve()),None,2)
    if not mod:raise OSError(c.get_last_error())
    resources=[]
    def item(_,typ,name,__):
        handle=find(mod,name,typ)
        data=c.string_at(lock(read(mod,handle)),size(mod,handle))
        if data.startswith(b"TPF0"):resources.append(data)
        return True
    try:enum(mod,10,enum_cb(item),0)
    finally:free(mod)
    return [Dfm(data).node() for data in resources]
