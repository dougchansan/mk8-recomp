"""Host test of play.pyw: saves, backups, settings and a broken install. Run from the folder that holds tools/."""
import importlib.machinery,importlib.util,sys,tempfile
sys.path.insert(0,"tools")
from pathlib import Path
l=importlib.machinery.SourceFileLoader('play','tools/play.pyw'); m=importlib.util.module_from_spec(importlib.util.spec_from_loader('play',l)); l.exec_module(m)
d=Path(tempfile.mkdtemp()); h=m.Home(d); h.save.parent.mkdir(parents=True); h.save.write_bytes(b'0'*m.SAVE_BYTES)
for i in range(14): h.save.write_bytes(bytes([i])*m.SAVE_BYTES); h.back_up_save(); h.back_up_save()
b=sorted((d/'save-backups').iterdir()); assert len(b)==10 and b[-1].read_bytes()[0]==13 and b[0].read_bytes()[0]==4
bad=d/'x.dat'; bad.write_bytes(b'1')
try: h.import_save(bad); assert 0
except ValueError: pass
assert h.save.read_bytes()[0]==13
good=d/'y.dat'; good.write_bytes(b'z'*m.SAVE_BYTES); h.import_save(good); assert h.save.read_bytes()==good.read_bytes()
for txt in ('[]','{"players":"8"}','{bad','{"players":9,"fullscreen":1}'): h.settings.write_text(txt); assert h.load()['players']==1,txt
for txt,want in (('{"smooth":false}',(60,'1080p',False,True)),('{"smooth":true}',(240,'1080p',False,True)),('{"rate":120,"size":"2160p","sharpen":true,"wide":false}',(120,'2160p',True,False)),('{"rate":[],"size":[],"wide":1}',(240,'1080p',False,False))):
    h.settings.write_text(txt); s=h.load(); assert (s['rate'],s['size'],s['sharpen'],s['wide'])==want,(txt,s)
(h.rt/'inputs').mkdir(); (h.rt/'inputs/inputs.json').write_text(m.json.dumps({'romfs':str(h.save),'files':{'NX_NACP':['title.nacp','00']}}))  # as build.py leaves it
seen=[]; popen,m.subprocess.Popen=m.subprocess.Popen,lambda *a,**k: seen.append(k['env'])
h.start({'players':3,'fullscreen':True,'rate':60,'size':'1080p','sharpen':False,'wide':False}); h.start({'players':3,'fullscreen':False,'rate':240,'size':'1440p','sharpen':True,'wide':True},['NX_FRAME_RATE=120'])
for n,r in ((2,240),(3,240),(4,240),(5,240),(6,120),(7,240),(8,120),(6,60)): h.start({'players':n,'fullscreen':False,'rate':r,'size':'1080p','sharpen':False,'wide':False})
assert [e.get('NX_FRAME_RATE') for e in seen[2:]]==['240','240','240','240','120','240','120',None]
assert [e.get('NX_ALL_VIEWS') for e in seen[2:]]==[None,'1','1','1','1','1','1',None]
assert [{e.get(k) for k in m.FAST}=={'1' if e.get('NX_FRAME_RATE') else None} for e in seen[2:]]==[True]*8; del seen[2:]
m.subprocess.Popen=popen; names=('NX_FULLSCREEN','NX_FRAME_RATE','NX_RES_SCALE','NX_FSR','NX_ULTRAWIDE')
assert [[e.get(n) for n in names] for e in seen]==[['1',None,None,None,None],['0','120','1440p','1','auto']]
print('ok',m.game_running())

# restore the oldest of ten backups while the current save differs
h2=m.Home(Path(tempfile.mkdtemp())); h2.save.parent.mkdir(parents=True)
for i in range(11): h2.save.write_bytes(bytes([i])*m.SAVE_BYTES); (h2.back_up_save() if i<10 else None)
o=sorted((h2.dir/'save-backups').iterdir())[0]; h2.import_save(o); assert h2.save.read_bytes()[0]==0 and sorted((h2.dir/'save-backups').iterdir())[-1].read_bytes()[0]==10
print('oldest backup restored')
# an install that breaks leaves nothing to start, and the save alone
real=m.stage; h2.exe.write_bytes(b'old')
def broken(*a): raise OSError('disk full')
m.stage=broken
try: h2.install('x'); assert 0
except OSError: pass
assert not h2.exe.exists() and h2.save.read_bytes()[0]==0; print('broken install refused')

# who has which controller
s=m.Seats(); s.update(['a','b'],set()); assert s.paths[:3]==['a','b','']
s.update(['b'],set()); assert s.paths[:2]==['','b']; s.update(['b','c'],set()); assert s.paths[:2]==['c','b']
s.choose(); s.update(['b','c'],set()); assert not any(s.paths)
s.update(['b','c'],{'b'}); assert s.paths[:2]==['b',''] and s.choosing; s.update(['b','c'],{'b','c'}); assert s.paths[:2]==['b','c'] and not s.choosing
s.update([],set()); assert not any(s.paths); s.update(['c'],set()); s.update(['c','b'],set()); assert s.paths[:2]==['b','c']  # the order outlives a game
s=m.Seats(); s.update(list('123456789'),set()); assert s.paths==list('12345678')
s=m.Seats(); s.update(['a'],set()); print(m.rows(3,s,[('a','Pad',True)]))
from pads import Pads
q=Pads(m.LOCAL/'sdl3/bin/SDL3.dll')
for _ in range(3): assert q.start(); print('controllers connected:',[n for _,n,_ in q.read()]); q.stop()
