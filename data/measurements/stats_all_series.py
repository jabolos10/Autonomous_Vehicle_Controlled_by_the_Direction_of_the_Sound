import csv, json, math, statistics as st
D='/home/claude/POLAR_DATA/'; R='/home/claude/autonomous_car_controlled_by_the_direction_of_the_sound/data/'
OK={0:'F',30:'FR',60:'RF',90:'R',120:'RB',150:'BR',180:'B',210:'BL',240:'LB',270:'L',300:'LF',330:'FL'}
ANG=list(range(0,360,30)); M='LRFB'
def rows(fn):
    return [r for r in csv.DictReader(l for l in open(fn) if not l.startswith('#'))]
def amp_series(key,title,fn,col,keep=lambda r:True,thr=None,note=''):
    R_=[r for r in rows(fn) if keep(r)]
    per={a:{'n':0,'hits':0,'below':0,'vals':[], 'win':[]} for a in ANG}
    seq=[]
    for r in R_:
        a=int(float(r['angle_deg'])); v={m:float(r[col+m]) for m in M}
        w=max(v,key=v.get); top=v[w]
        p=per[a]
        if thr is not None and top<thr:
            p['below']+=1; seq.append((a,None)); continue
        p['n']+=1; h=w in OK[a]; p['hits']+=h; p['vals'].append(v); p['win'].append(w); seq.append((a,h)); p['last']=v; p['lastHit']=h
    out=[]
    for a in ANG:
        p=per[a]
        if p['vals']:
            mean={m:sum(x[m] for x in p['vals'])/len(p['vals']) for m in M}
            s=sorted(mean.values(),reverse=True); mw=max(mean,key=mean.get)
            ratios=[]
            for x in p['vals']:
                ss=sorted(x.values(),reverse=True); ratios.append(ss[0]/max(ss[1],1e-9))
            out.append({'a':a,'n':p['n'],'hits':p['hits'],'below':p['below'],'mean':{m:round(mean[m],1) for m in M},'meanWin':mw,
                        'last':{m:round(p['last'][m],1) for m in M},'lastHit':p['lastHit'],'lastWin':max(p['last'],key=p['last'].get),
                        'wins':''.join(p['win']),'medRatio':round(st.median(ratios),2)})
        else:
            out.append({'a':a,'n':0,'hits':0,'below':p['below'],'mean':None,'meanWin':None,'wins':'','medRatio':None})
    # final per angle = last counted measurement at that angle
    last={}
    for a,h in seq:
        if h is not None: last[a]=h
    final=sum(1 for a in ANG if last.get(a))
    tot=sum(p['n'] for p in out); hits=sum(p['hits'] for p in out); below=sum(p['below'] for p in out)
    allratios=[]
    for r in R_:
        v=sorted((float(r[col+m]) for m in M),reverse=True)
        if thr is None or v[0]>=thr: allratios.append(v[0]/max(v[1],1e-9))
    return {'key':key,'title':title,'kind':'amp','final':final,'finalOf':sum(1 for a in ANG if a in last),'hits':hits,'n':tot,'below':below,
            'medRatio':round(st.median(allratios),2),'angles':out,'note':note}
S=[]
ex1={15,18,19,20,23,24}
S.append(amp_series('t3_pods_05','3 kHz tone · pods · 0.5 m',D+'tone_3khz_pods_indoor_0p5m_blanket_2911.csv','amp',lambda r:int(r['n']) not in ex1,
   note='29 Nov. Rows 23–24 (speaker at the wrong position), 18 (noise during the measurement) and 15, 19, 20 (speaker not aimed at the car) left out.'))
S.append(amp_series('t3_bare_05','3 kHz tone · bare mics · 0.5 m',D+'tone_3khz_bare_0p5m_3011.csv','amp',
   lambda r: not (int(float(r['angle_deg'])) in (270,300) and int(r['n'])<65),
   note='30 Nov. 270° and 300° repeated after a thicker blanket was hung on the opposite side of the room; the earlier tries at these two angles are replaced.'))
S.append(amp_series('clap_pods_1','Claps · pods · 1 m',D+'clap_pods_1m_3011.csv','pk',thr=450,
   note='30 Nov. Claps below the 450 threshold are ignored by the car and are not counted as misses.'))
S.append(amp_series('clap_bare_1','Claps · bare mics · 1 m',D+'clap_bare_1m_3011.csv','pk',thr=450,
   note='30 Nov. One measurement removed (mis-click with a strong echo). Claps below the 450 threshold are not counted.'))
S.append(amp_series('t3_pods_1_plain','3 kHz tone · pods · 1 m · no damping',D+'tone_3khz_pods_indoor_1m_blanket_2911.csv','amp',
   note='29 Nov. Only the floor covered with blankets.'))
S.append(amp_series('t3_pods_1_damped','3 kHz tone · pods · 1 m · damped',D+'tone_3khz_pods_indoor_1m_blanket_pillows_2911.csv','amp',
   note='29 Nov. Pillows and blankets moved around to damp wall reflections, angle by angle; result = last measurement at each angle. Tries made while the damping was being changed are not a fair hit rate.'))
S.append(amp_series('t1_pods_05','1 kHz tone · pods · 0.5 m',D+'tone_1khz_pods_indoor_0p5m_2911.csv','amp',lambda r:int(r['n']) not in (1,2),
   note='29 Nov. Rows 1–2 were silence.'))
S.append(amp_series('t1_pods_1','1 kHz tone · pods · 1 m',R+'polar/tone_1khz_pods_indoor_1m.csv','amp',note='19 Nov.'))
S.append(amp_series('t440_pods_amp','440 Hz tone · pods · 0.5 m (loudest mic)',D+'tone_440_pods_0p5m_3011.csv','amp',note='30 Nov.'))
S.append(amp_series('t440_bare_amp','440 Hz tone · bare mics · 0.5 m (loudest mic)',D+'tone_440_bare_0p5m_3011.csv','amp',note='30 Nov.'))

# phase method
def w(x): return (x+180)%360-180
def cd(a,b): d=abs(a-b)%360; return min(d,360-d)
EDGE=140
def est(x,y,aF,aB,ox,oy,r):
    yy=w(y-oy)
    if abs(yy)>EDGE: yy=abs(yy) if aF>=aB else -abs(yy)
    return math.degrees(math.atan2(w(x-ox),yy/r))%360
def load(fn):
    P=[]
    for r in rows(fn):
        f=lambda k:float(r[k]); P.append((int(r['n']),f('angle_deg'),w(f('phR')-f('phL')),w(f('phF')-f('phB')),f('ampF'),f('ampB')))
    return P
def err(P,ox,oy,r): return sum(cd(est(x,y,F,B,ox,oy,r),a) for _,a,x,y,F,B in P)/len(P)
def grid(P):
    best=None
    for ox in range(-40,41,2):
        for oy in range(-60,121,2):
            for r in (0.8,0.9,1.0,1.1,1.2,1.3,1.4,1.5,1.6):
                e=err(P,ox,oy,r)
                if best is None or e<best[0]: best=(e,ox,oy,r)
    return best
PH=[]
for key,title,fn in (('ph_pods','Phase method · 440 Hz · pods · 0.5 m',D+'tone_440_pods_0p5m_3011.csv'),('ph_bare','Phase method · 440 Hz · bare mics · 0.5 m',D+'tone_440_bare_0p5m_3011.csv')):
    P=load(fn); e,ox,oy,r=grid(P)
    pts=[{'n':n,'a':a,'est':round(est(x,y,F,B,ox,oy,r),1),'err':round(cd(est(x,y,F,B,ox,oy,r),a),1),'sgn':round(w(est(x,y,F,B,ox,oy,r)-a),1)} for n,a,x,y,F,B in P]
    cv=[]
    for ang in sorted(set(t[1] for t in P)):
        Q=[t for t in P if t[1]!=ang]; _,o1,o2,rr=grid(Q)
        cv+=[cd(est(x,y,F,B,o1,o2,rr),a) for _,a,x,y,F,B in P if a==ang]
    per=[]
    for a in ANG:
        E=[p for p in pts if p['a']==a]
        per.append({'a':a,'n':len(E),'meanEst':round(math.degrees(math.atan2(sum(math.sin(math.radians(p['est'])) for p in E),sum(math.cos(math.radians(p['est'])) for p in E)))%360) if E else None,
                    'meanErr':round(sum(p['err'] for p in E)/len(E),1) if E else None,'maxErr':round(max(p['err'] for p in E)) if E else None})
    errs=[p['err'] for p in pts]
    PH.append({'key':key,'title':title,'kind':'phase','params':{'offRL':ox,'offFB':oy,'ratio':r,'edge':EDGE},'n':len(pts),
               'meanErr':round(sum(errs)/len(errs),1),'maxErr':round(max(errs)),'within30':sum(e<=30 for e in errs),
               'cvMean':round(sum(cv)/len(cv),1),'cvMax':round(max(cv)),'cvWithin30':sum(e<=30 for e in cv),'pts':pts,'angles':per})
# phase at 3 kHz (fails) best-case
def best_plain(fn,excl=()):
    P=[]
    for r in rows(fn):
        if int(r['n']) in excl: continue
        if 'tone_3khz_bare' in fn and int(float(r['angle_deg'])) in (270,300) and int(r['n'])<65: continue
        f=lambda k:float(r[k]); P.append((f('angle_deg'),w(f('phR')-f('phL')),w(f('phF')-f('phB'))))
    b=min((sum(cd(math.degrees(math.atan2(w(x-ox),w(y-oy)))%360,a) for a,x,y in P)/len(P)) for ox in range(-180,180,4) for oy in range(-180,180,4))
    return round(b,1)
ph3={'pods':best_plain(D+'tone_3khz_pods_indoor_0p5m_blanket_2911.csv',ex1),'bare':best_plain(D+'tone_3khz_bare_0p5m_3011.csv')}
# loudest-mic angle error (quantised to 4 directions)
def quant_err(s):
    E=[]
    for p in s['angles']:
        pass
    return None
def amp_angle_err(fn,col,keep=lambda r:True):
    E=[]
    for r in rows(fn):
        if not keep(r): continue
        v={m:float(r[col+m]) for m in M}; w_=max(v,key=v.get); d={'L':270,'R':90,'F':0,'B':180}[w_]
        E.append(cd(d,float(r['angle_deg'])))
    return round(sum(E)/len(E),1)
qerr={'t3_pods':amp_angle_err(D+'tone_3khz_pods_indoor_0p5m_blanket_2911.csv','amp',lambda r:int(r['n']) not in ex1),
      't440_pods':amp_angle_err(D+'tone_440_pods_0p5m_3011.csv','amp'),'t440_bare':amp_angle_err(D+'tone_440_bare_0p5m_3011.csv','amp')}
# car
car=rows(D+'car_tone3k_clap_decisions_3011.csv')
carres={'tone':[sum(1 for r in car if r['mode']=='tone3k' and r['direction']==r['expected']),sum(1 for r in car if r['mode']=='tone3k')],
        'clap':[sum(1 for r in car if r['mode']=='clap' and r['direction']==r['expected']),sum(1 for r in car if r['mode']=='clap')]}
hist=rows(R+'direction_test/direction_test_2m_summary.csv')
out={'amp':S,'phase':PH,'phase3k':ph3,'quantErr':qerr,'car':carres,'oct':hist}
json.dump(out,open('/tmp/claude-0/-home-claude/745e27c2-8051-5352-9a01-a4a67c90af47/scratchpad/report/data.json','w'))
for s in S: print(f"{s['key']:18} final {s['final']}/{s['finalOf']}  all {s['hits']}/{s['n']}  below {s['below']}  medRatio {s['medRatio']}")
for p in PH: print(p['key'],p['params'],'mean',p['meanErr'],'max',p['maxErr'],'w30',p['within30'],'/',p['n'],'| cv',p['cvMean'],p['cvMax'],p['cvWithin30'])
print('phase 3k best-case',ph3,'quantErr',qerr,'car',carres)

# car test 01.12: exact angle (440 Hz phase), motors off
C=list(csv.DictReader(open(D+'car_angle440_bench_0112.csv')))
def pts(rows): return [{'n':int(r['n']),'a':int(r['true_angle_deg']),'est':int(r['angle_deg']),'err':int(r['error_deg'])} for r in rows]
used=[r for r in C if r['status']=='used']
first=[r for r in C if r['status'] in ('used','first_pass_superseded') and int(r['n'])<=47]
def summ(rows):
    e=[int(r['error_deg']) for r in rows]; return {'n':len(e),'mean':round(sum(map(abs,e))/len(e),1),'max':max(map(abs,e)),'bias':round(sum(e)/len(e),1)}
per={}
for r in used: per.setdefault(int(r['true_angle_deg']),[]).append(abs(int(r['error_deg'])))
out['car440']={'final':pts(used),'first':pts(first),'tracking':[int(r['angle_deg']) for r in C if r['status']=='tracking' or (r['status']=='used' and 198<=int(r['n'])<=200)],
  'sFinal':summ(used),'sFirst':summ(first),'perAngleMean':round(sum(sum(v)/len(v) for v in per.values())/len(per),1),
  'rows':[{k:r[k] for k in ('n','true_angle_deg','angle_deg','error_deg','status','note')} for r in C]}
json.dump(out,open('/tmp/claude-0/-home-claude/745e27c2-8051-5352-9a01-a4a67c90af47/scratchpad/report/data.json','w'))
print('car440',out['car440']['sFinal'],out['car440']['sFirst'],out['car440']['perAngleMean'],out['car440']['tracking'])
