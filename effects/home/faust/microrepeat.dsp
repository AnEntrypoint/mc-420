import("stdfaust.lib");

SR   = 48000.0;
BS   = 64;
STEP = 1.0/16.0;

DIV = 0;
MLB = 0;
RECORDEDBEATS = 16;

MR_MAX = 96000;

divSafe     = max(1, DIV);
beatsSafe   = max(1, RECORDEDBEATS);
roundNearest(x) = floor(x + 0.5);
beatBlocks  = max(1, int(roundNearest(MLB / beatsSafe)));
sliceBlocks = max(1, int(roundNearest(beatBlocks / divSafe)));
sliceLenRaw = sliceBlocks * BS;
sliceLen    = min(MR_MAX, sliceLenRaw);

active = (DIV != 0) & (MLB >= beatsSafe);

activePrev = active : mem;
engageEdge = active & (activePrev < 0.5);

lastIdxBeforeIntOverflow = 2147483646;
wholeSlicesNearHalfIntRange = int(1073741824 / max(1, sliceLen)) * max(1, sliceLen);

sampleIdxSinceEngage = counter ~ _
with {
    advancedOrRewoundByWholeSlices(prev) = select2(prev >= lastIdxBeforeIntOverflow, prev + 1, prev + 1 - wholeSlicesNearHalfIntRange);
    counter(prev) = ba.if(engageEdge, 0, advancedOrRewoundByWholeSlices(prev));
};

capturingFreshContent = active & (sampleIdxSinceEngage < sliceLen);

captureThenReplayRing(live) = replayedSignal
with {
    parkedWritePos = int(ba.if(capturingFreshContent, sampleIdxSinceEngage, MR_MAX - 1));
    wrappedReadPos = int(ba.if(sliceLen > 0, sampleIdxSinceEngage % max(1, sliceLen), 0));
    ringStoredSample = rwtable(MR_MAX, 0.0, parkedWritePos, live, wrappedReadPos);
    replayedSignal = ba.if(capturingFreshContent, live, ringStoredSample);
};

blockIdx    = int(sampleIdxSinceEngage / BS);
sampInBlock = sampleIdxSinceEngage - blockIdx*BS;
wetStartOfBlock = min(1.0, blockIdx * STEP);
wetEndOfBlock   = min(1.0, (blockIdx + 1) * STEP);
blockRateWetRamp = ba.if(active, wetStartOfBlock + (wetEndOfBlock - wetStartOfBlock) * (sampInBlock / BS), 0.0);

microrepeatCrossfade(live) = live*(1.0 - blockRateWetRamp) + repeatedSignal*blockRateWetRamp
with {
    repeatedSignal = captureThenReplayRing(live);
};

process = microrepeatCrossfade;
