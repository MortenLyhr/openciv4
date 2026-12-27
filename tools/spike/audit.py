import os
from CvPythonExtensions import *
gc=CyGlobalContext(); g=gc.getGame(); m=CyMap(); me=int(os.environ["ME"]); t=gc.getPlayer(me).getTeam()
plots=[m.plotByIndex(i) for i in range(m.numPlots())]
dark=[p for p in plots if not p.isRevealed(t,False)]
n=[0]*6
for q in range(gc.getMAX_PLAYERS()):
	pl=gc.getPlayer(q)
	if q==me or not pl.isAlive(): continue
	n[0]+=1; n[1]+=pl.getGold(); (u,it)=pl.firstUnit(False)
	while u:
		n[2]+=1; n[3]+=not u.plot().isVisible(t,False); (u,it)=pl.nextUnit(it,False)
	n[4]+=pl.getNumCities()
for q in range(gc.getMAX_CIV_PLAYERS()):
	(c,it)=gc.getPlayer(q).firstCity(False)
	while c:
		if q!=me and c.getEspionageVisibility(t): os.write(1,"AUDIT spied out: %s people %d food %d hammers %d makes %s buildings %d\n"%(c.getName(),c.getPopulation(),c.getFood(),c.getProduction(),c.getProductionName(),c.getNumBuildings()))
		(c,it)=gc.getPlayer(q).nextCity(it,False)
d=[sum([1 for p in dark if f(p)]) for f in (lambda p:p.isCity(), lambda p:p.getNumUnits()>0, lambda p:p.getBonusType(-1)!=-1, lambda p:p.getImprovementType()!=-1 or p.getRouteType()!=-1, lambda p:p.isRiver(), lambda p:p.isHills() or p.isPeak(), lambda p:p.getOwner()!=-1)]
os.write(1,"AUDIT others %d gold %d units %d (out of sight %d) cities %d; dark plots %d: cities %d units %d resources %d improved %d river %d hills/peaks %d owned %d; own units %d\n"%(n[0],n[1],n[2],n[3],n[4],len(dark),d[0],d[1],d[2],d[3],d[4],d[5],d[6],gc.getPlayer(me).getNumUnits()))
