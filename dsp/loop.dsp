import("stdfaust.lib");

SR       = 48000.0;
MAXLEN   = 48000 * 60;
KSEAM    = 240;
NLOOPERS = 20;

oneLooper(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow, masterTurns) = out : attachLevel
with {
    recN  = button("rec");
    playN = checkbox("play");
    volN  = hslider("vol", 1.0, 0.0, 1.0, 0.001);
    isSourceN = checkbox("sidechainsrc");
    duckGain  = 1.0 - sidechainEnv * (1.0 - isSourceN);
    finishReqN    = button("finishreq");
    finishTargetN = hslider("finishtarget", 0, 0, MAXLEN, 1);
    latencyBiasN  = hslider("latencybias", 0, -MAXLEN, MAXLEN, 1);
    eraseN = button("erase");
    firstTakeAge = hslider("firsttakeage", -1, -1, MAXLEN, 1);
    wipe   = max(clearAll, eraseN);
    audibleTarget = playN * (1.0 - wipe);
    stopFadeStep(prev) = prev + max(0.0 - 1.0 / KSEAM, min(1.0 / KSEAM, audibleTarget - prev));
    audible = stopFadeStep ~ _;

    beatsPerMasterLen = max(1.0, recordedBeats);
    oneBeat = max(1.0, masterLen / beatsPerMasterLen);
    wrapAbs(p, len) = p - floor(p / float(len)) * float(len);

    takeState(finPrev, actPrev, widxPrev, wlenPrev, rsmPrev, coffPrev, rposPrev, gatePrev, sPrev, vPrev, foldPrev, tailPrev) =
        (finNext, actNext, widxNext, wlenNext, rsmNext, coffNext, rposNext, gateNext, sNext, vNext, foldNext, tailNext)
    with {
        recPrevEdge = recN : mem;
        armPulse = (recN > 0.5) & (recPrevEdge < 0.5);
        armEdge = armPulse;

        gridAppears = (masterLen >= 0.5) & (masterLen' < 0.5);
        armedOnGrid = ba.sAndH((recN > 0.5) & (recN' < 0.5), masterLen);
        anchorNow = gridAppears & (gatePrev > 0.5) & (armedOnGrid != masterLen);
        anchorRate = max(0.1, min(8.0, effSpeed / max(0.1, abs(manualSpeed))));
        passed = floor((firstTakeAge * anchorRate - masterPhase) / max(1.0, masterLen) + 0.5) * masterLen;
        anchored = ba.if(firstTakeAge >= 0, (firstTakeAge - (widxPrev + 1)) * anchorRate - passed,
                         masterPhase - (widxPrev + 1) * anchorRate);
        rsmNext = ba.if(armEdge, masterPhase, ba.if(anchorNow, anchored, rsmPrev));
        coffKept = ba.if(anchorNow, 0.0 - masterTurns * masterLen, coffPrev);

        finNext = ba.if(armEdge, 0, ba.if(finishReqN > 0.5, 1, finPrev));
        recKeepAlive = (recN > 0.5) | finNext;
        actNext = ba.if(armEdge, 1.0, ba.if(recKeepAlive, actPrev, 0.0));

        gateOf(x) = (actNext > 0.5) * (1.0 - finNext * (x >= finishTargetN));
        gateCur = gateOf(widxPrev);
        widxNext = ba.if(armEdge, 0,
                    ba.if(gateCur, min(widxPrev + 1, MAXLEN - 1), widxPrev));

        finishEdge = (gateCur < 0.5) & (gatePrev > 0.5);
        gateNext = gateCur;

        writeIdxForLatch = ba.if(finNext, finishTargetN, float(widxNext));
        intendedTakeLen = ba.if(finishTargetN > 0.5, finishTargetN, writeIdxForLatch);
        finishTakeLen = max(1.0, intendedTakeLen);
        takeLenBeats = finishTakeLen / beatLenNow;
        gridPickEps = 0.01;
        anchorGridBeats = ba.if(takeLenBeats > 16.0 + gridPickEps, 16.0,
                           ba.if(takeLenBeats > 8.0 + gridPickEps, 8.0,
                             ba.if(takeLenBeats > 4.0 + gridPickEps, 4.0,
                               ba.if(takeLenBeats > 2.0 + gridPickEps, 2.0,
                                 ba.if(takeLenBeats > 1.0 + gridPickEps, 1.0,
                                   ba.if(takeLenBeats > 0.5 + gridPickEps, 0.5,
                                     ba.if(takeLenBeats > 0.25 + gridPickEps, 0.25, 0.125)))))));
        anchorGridLenNow = max(1.0, min(anchorGridBeats * beatLenNow, masterLen));
        gridMultiple = max(1.0, ceil(finishTakeLen / anchorGridLenNow - gridPickEps));
        snappedWrapLen = ba.if(finishTargetN > 0.5, finishTakeLen,
                         ba.if(masterLen < 0.5, finishTakeLen,
                         ba.if(abs(finishTakeLen - masterLen) < 0.5, finishTakeLen,
                               gridMultiple * anchorGridLenNow)));
        wlenNext = ba.if(finishEdge, max(1.0, snappedWrapLen), wlenPrev);
        beatLenNow = ba.if(masterLen < 0.5, oneBeat, oneBeat / ratioClamped);
        sNext = ba.if(armEdge, 1.0,
                 ba.if(finishEdge, ba.if(masterLen < 0.5, 1.0, 1.0 / ratioClamped), sPrev));
        foldNext = ba.if(armEdge, foldNow, ba.if(foldNow > 0.5, 1.0, foldPrev));
        stopPressed = (actNext > 0.5) & (finNext > 0.5) & (finPrev < 0.5);
        punchLatched = ba.if(stopPressed | (finishEdge & (finNext < 0.5)), manualSafe, vPrev);
        vNext = ba.if(armEdge | (finishEdge & (foldNext > 0.5)), 1.0, punchLatched);
        vBaked = vNext != 1.0;
        speedForTake = ba.if(vBaked, vNext / manualSafe, 1.0);

        wrapLenCur = max(1, wlenNext);
        cycleInc = ba.if(masterLen < 0.5, wrapLenCur, sNext * masterLen);
        coffNext = ba.if(armEdge, 0.0,
                    ba.if(finishEdge, wrapAbs(sNext * (coffKept + masterTurns * masterLen), wrapLenCur),
                    ba.if(gateCur > 0.5, coffKept + masterTurns * masterLen,
                    ba.if(masterTurns != 0, wrapAbs(coffKept + masterTurns * cycleInc, wrapLenCur), coffKept))));
        absPos = wrapAbs(sNext * (masterPhase - rsmNext) + latencyBiasN + coffNext, wrapLenCur);
        speedClamped = max(0.1, min(8.0, effSpeed));
        manualSafe = max(0.1, abs(manualSpeed));
        ratioClamped = max(0.1, min(8.0, effSpeed / manualSafe));
        varispeedActive = (manualSafe != 1.0) | vBaked;
        manualPunchActive = abs(effSpeed - 1.0) > 0.3;
        resyncCoeff = ba.if(manualPunchActive | vBaked, 0.0, 0.0005);
        wrapDelta(prev) = wrapAbs(absPos - prev + wrapLenCur * 0.5, wrapLenCur) - wrapLenCur * 0.5;
        rposNext = ba.if(armEdge | finishEdge, absPos,
                    ba.if(varispeedActive,
                          wrapAbs(rposPrev + speedClamped * sNext * speedForTake + wrapDelta(rposPrev) * resyncCoeff, wrapLenCur),
                          absPos));
        tailLimit = min(int(wrapLenCur) + KSEAM + 3, MAXLEN - 1);
        tailStillWritingOrGone = tailPrev < tailLimit;
        wipeDropsTail = (wipe >= 0.5) & (tailStillWritingOrGone | (audible' <= 0.0));
        tailKept = ba.if(armEdge | wipeDropsTail, -1, ba.if(finishEdge & (widxNext + 1 >= wrapLenCur), widxNext, tailPrev));
        tailNext = ba.if((gateCur < 0.5) & (tailKept >= 0) & (tailKept < tailLimit), tailKept + 1, tailKept);
    };

    takeStateBus = (_,_,_,_,_,_,_,_,_,_,_,_) ~ takeState;
    pickState(k) = takeStateBus : (par(j, 12, *(j == k)) :> _);
    fin = pickState(0);
    act = pickState(1);
    widxRaw = pickState(2);
    wlenRaw = pickState(3);
    rsm = pickState(4);
    coff = pickState(5);
    readPos = pickState(6);
    gateNow = pickState(7);

    wrapLen = max(1, wlenRaw);
    recordingGateNow = gateNow;

    tailEnd = pickState(11);
    tailWrite = (recordingGateNow < 0.5) & (tailEnd >= 0) & (tailEnd != tailEnd') & (tailEnd != widxRaw);
    writeVal = prevFiltIn * (recordingGateNow | tailWrite) * (1.0 - wipe);
    writeAt = ba.if(tailWrite, tailEnd, ba.if((recordingGateNow < 0.5) & (tailEnd >= 0), MAXLEN, widxRaw));
    tailReady = tailEnd >= int(wrapLen) + KSEAM + 3;
    readBase = int(readPos);
    readFrac = readPos - floor(readPos);
    unwrapped = tailReady & (readBase >= 1) & (readBase + 2 < MAXLEN);
    tableAt(i) = rwtable(MAXLEN + 1, 0.0, writeAt, writeVal, i);
    tapAt(k) = tableAt(ba.if(unwrapped, max(0, min(readBase + k, MAXLEN - 1)),
                             int(wrapAbs(float(readBase + k), wrapLen)) % MAXLEN));
    past = wrapLen + readPos;
    pastAt(k) = tableAt(max(0, min(int(past) + k, MAXLEN - 1)));
    tapM1 = tapAt(-1);
    tapP0 = tapAt(0);
    tapP1 = tapAt(1);
    tapP2 = tapAt(2);
    catmullRom(fr, ym1, y0, y1, y2) =
        y0 + 0.5 * fr * ((y1 - ym1)
                       + fr * ((2.0*ym1 - 5.0*y0 + 4.0*y1 - y2)
                             + fr * (3.0*(y0 - y1) + y2 - ym1)));
    wrapped = catmullRom(readFrac, tapM1, tapP0, tapP1, tapP2);
    continuation = catmullRom(past - floor(past), pastAt(-1), pastAt(0), pastAt(1), pastAt(2));
    delayed = ba.if(tailReady & (readPos < KSEAM), continuation + (readPos / KSEAM) * (wrapped - continuation), wrapped);
    hold = delayed * (1.0 - recordingGateNow);
    record = prevFiltIn * recordingGateNow * (1.0 - wipe);
    loopSig = record + hold;
    out = loopSig * audible * (1.0 - recordingGateNow) * volN * duckGain;
    levelMeter = hbargraph("level", 0.0, 1.0);
    writeIdxMeter = hbargraph("writeidx", 0.0, float(MAXLEN));
    attachWriteIdx(x) = attach(x, x*0.0 + float(widxRaw) : writeIdxMeter);
    wrapLenMeter = hbargraph("wraplen", 0.0, float(MAXLEN));
    attachWrapLen(x) = attach(x, x*0.0 + float(wrapLen) : wrapLenMeter);
    readPosMeter = hbargraph("readposdiag2", 0.0, float(MAXLEN));
    attachReadPos(x) = attach(x, x*0.0 + float(readPos) : readPosMeter);
    stateFlagsMeter = hbargraph("stateflagsdiag", 0.0, 15.0);
    stateFlags = fin*2.0 + act*4.0 + gateNow*8.0;
    attachStateFlags(x) = attach(x, x*0.0 + stateFlags : stateFlagsMeter);
    levelPeakDecay = pow(0.001, 1.0/4096.0);
    levelPeakFollow(x) = loop ~ _
    with {
        loop(prev) = max(abs(x), prev * levelPeakDecay);
    };
    attachLevel(x) = attach(x, levelPeakFollow(x) : levelMeter) : attachWriteIdx : attachWrapLen : attachReadPos : attachStateFlags;
};

looperOuts(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow, masterTurns) =
    par(i, NLOOPERS, vgroup("looper%2i", oneLooper(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow, masterTurns)));

loopEngine(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow) =
    in, loopSum, loopSolos
with {
    masterPhasePrev = masterPhase : mem;
    masterStep = masterPhase - masterPhasePrev;
    masterTurns = (masterStep < 0.0 - masterLen * 0.5) - (masterStep > masterLen * 0.5);

    outs = looperOuts(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow, masterTurns);
    loopSum = outs :> _;
    loopSolos = outs;
};

process(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow) = loopEngine(in, prevFiltIn, clearAll, effSpeed, manualSpeed, masterPhase, masterLen, sidechainEnv, recordedBeats, foldNow);
