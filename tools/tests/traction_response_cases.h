#include <cmath>
#include <initializer_list>
// Host-only exercises for the real speedPidCompute. No GPIO, UART or NVS.
// Run through traction_health_regression.py with the 21-Dec field calibration.
static void exerciseTractionResponse() {
    using Mode = SpeedPidMode;
    auto step = [](float measured, float target=1.f, bool allowed=true,
                   bool feedback=true, bool stall=false) {
        SpeedPidControlOutput out{};
        assert(speedPidCompute(target, measured, feedback, stall, .031f, out, 1.f, allowed));
        assert(out.throttlePercent >= 0 && out.throttlePercent <= 100);
        assert(out.brakePercent >= 0 && out.brakePercent <= 30);
        return out;
    };
    auto approach = [&]() {
        speedPidReset();
        for (int i=0; i<35; ++i) step(0);
        for (int i=0; i<100; ++i) step(.8f);
        for (int i=0; i<30; ++i) step(.94f);
    };
    float effort[2][2]{};
    int first40[2][2]{};
    for (int k=0;k<2;++k) for (int u=0;u<2;++u) {
        assert(speedPidSetTunings({10,k ? 2.25f : 2.f,0}));
        assert(speedPidSetThrottleSlewUpPctPerSec(u ? 60 : 50));
        speedPidReset();
        for(int i=1;i<=190;++i) {
            auto out=step(i<35 ? 0.f : .75f);
            if(out.throttlePercent>=40 && !first40[k][u]) first40[k][u]=i;
            effort[k][u]=out.throttlePercent;
        }
        approach();
        // Plausible interpolated inputs between F4 3936 and 3937 in L2.
        step(.995f);
        auto before=step(1.018f);
        auto small=step(1.04f);
        assert(small.measuredFilteredMps>1 && small.mode==Mode::kNormal);
        assert(small.throttlePercent<before.throttlePercent && small.brakePercent==0);
        assert(before.iTerm>1 && small.iTerm<before.iTerm);
        assert(fabsf(small.iTerm-before.iTerm+.5f*(before.throttlePercent-small.throttlePercent))<.001f);
        auto back=step(.94f);
        assert(back.mode==Mode::kNormal && back.iTerm==small.iTerm);
        SpeedTraceEvent event{};
        assert(speedPidTrace(0,event) && event.cause==SpeedTraceCause::Recovered);
        assert(event.count==12 && event.samples[10].timer==.031f);
        assert(!speedPidTrace(8,event));
        assert(fabsf(before.throttlePercent-small.throttlePercent-
                     40*.031f*(small.measuredFilteredMps-1)/.05f)<.001f);
        auto again=step(1.055f);
        assert(again.measuredFilteredMps>1 && again.mode==Mode::kNormal);
        for(int j=0;j<6;++j) {
            auto sustained=step(1.02f);
            assert(sustained.mode==Mode::kNormal && sustained.iTerm<=again.iTerm && sustained.iTerm>=0);
            assert(sustained.throttlePercent<again.throttlePercent);
            again=sustained;
        }
        auto trip=step(1.02f);
        assert(trip.mode==Mode::kOverspeed && trip.iTerm==0);
        assert(speedPidTrace(0,event) && event.cause==SpeedTraceCause::Persistent);
        assert(event.samples[11].timer>=.240f && event.samples[10].timer<.240f);
        assert(speedPidTrace(1,event) && event.cause==SpeedTraceCause::Recovered);
        for(int i=0;i<50;++i) {
            auto next=step(1.02f);
            assert(next.mode==Mode::kOverspeed && next.throttlePercent<=trip.throttlePercent);
            trip=next;
        }
        assert(trip.throttlePercent==0 && step(.9f).mode==Mode::kNormal);
        approach();
        assert(step(1.10f,1.f,false).mode==Mode::kOverspeed);
        approach();
        assert(step(1.50f).mode==Mode::kOverspeed);
        assert(speedPidTrace(0,event) && event.cause==SpeedTraceCause::Limit);
        assert(step(1.30f).brakePercent>0);
        approach();
        assert(step(.99f,.90f).mode==Mode::kOverspeed);
        for(int i=0;i<50;++i) assert(step(0,0).throttlePercent==0);
        assert(step(0,0).mode==Mode::kNormal);
        approach();
        for (int i=0;i<100;++i) {
            auto lost=step(.98f,1.f,true,false,i>0);
            assert(lost.failsafeActive && lost.throttlePercent==0 && !lost.stallAssistActive);
        }
        step(0,0);
        assert(!step(0,1.f,true,false).failsafeActive);
        // An early overspeed must not reopen startup grace.
        speedPidReset();
        assert(step(.4f).mode==Mode::kOverspeed);
        assert(step(.4f,1.f,true,false).failsafeActive);
        approach();
        assert(speedPidSetOverspeedReleaseHysteresisMps(0));
        assert(step(1.10f).mode==Mode::kOverspeed);
        assert(speedPidSetOverspeedReleaseHysteresisMps(.30f));
        approach();
        assert(speedPidSetOverspeedBrakeDeadbandPercent(.1f));
        auto brake=step(1.10f);
        assert(brake.mode==Mode::kOverspeed && brake.brakePercent>0);
        assert(speedPidSetOverspeedBrakeDeadbandPercent(3));
    }
    for(int j=0;j<2;++j) {
        assert(first40[j][1]>0 && first40[j][1]<first40[j][0]);
        assert(effort[1][j]>effort[0][j]);
    }
    // Neutral and a new demand start again at the normal slew rate.
    approach();
    speedPidReset();
    auto recovered=step(.09f);
    assert(recovered.throttlePercent<=.031f*60+.001f);
    assert(!recovered.stallAssistActive);
    SpeedTraceEvent newest{}, oldest{};
    assert(speedPidTrace(0,newest) && speedPidTrace(7,oldest) && newest.id-oldest.id==7);
    assert(speedPidSetTunings({10,2,0}));
    assert(speedPidSetThrottleSlewUpPctPerSec(50));
    // Neutral coast during repeated relay resets must preserve the ring.
    for (int i=0;i<40;++i) {
        speedPidReset();
        auto coast = step(.15f,0.f);
        assert(coast.throttlePercent == 0);
    }
    SpeedTraceEvent saved{};
    assert(speedPidTrace(0,saved) && saved.id == newest.id);
    assert(speedPidTrace(7,saved) && saved.id == oldest.id);
    // Field curve 30/65. Return inside the deadband to isolate stored I.
    assert(speedPidSetThrottleBaseAtMaxSpeedPercent(65));
    auto cruise = [&]() {
        speedPidReset();
        for (int i=0;i<70;++i) step(0,1.6f);
        for (int i=0;i<100;++i) step(1.4f,1.6f);
        for (int i=0;i<30;++i) step(1.59f,1.6f);
        auto out=step(1.59f,1.6f);
        assert(out.mode==Mode::kNormal && out.iTerm>1);
        return out.iTerm;
    };
    auto recover = [&]() {
        for (int i=0;i<30;++i) {
            auto out=step(1.59f,1.6f);
            if (out.mode==Mode::kNormal) return out.iTerm;
            assert(out.mode==Mode::kOverspeed && out.iTerm==0);
        }
        assert(false);
        return -1.f;
    };
    // One Hall pulse straddling the PI deadband must not latch the full hold.
    for (float peak : {1.649f,1.651f,1.724f,1.726f}) {
        cruise();
        auto prior=step(1.59f,1.6f);
        auto out=step(1.59f+(peak-1.59f)*.076f/.031f,1.6f);
        assert(fabsf(out.measuredFilteredMps-peak)<.0001f);
        if (peak>1.7251f) {
            assert(out.mode==Mode::kOverspeed && out.brakePercent>0 && out.iTerm==0);
            continue;
        }
        assert(out.mode==Mode::kNormal && out.brakePercent==0);
        float drop=prior.throttlePercent-out.throttlePercent;
        assert(drop>0 && drop<=45.f*.031f+.001f);
        float expected=prior.iTerm+2.f*out.errorMps*.031f-.5f*drop;
        assert(fabsf(out.iTerm-expected)<.001f);
        assert(fabsf(out.pidUnsatOutput-out.pTerm-out.iTerm-out.dTerm)<.001f);
        assert(out.throttlePidDeltaPercent==out.pidSatOutput);
    }
    // Crossing the two easing ranges does not restart confirmation.
    cruise();
    for (int j=0;j<7;++j) {
        auto out=step(j<3 ? 1.64f : 1.69f,1.6f);
        assert(out.mode==Mode::kNormal && out.brakePercent==0);
    }
    assert(step(1.69f,1.6f).mode==Mode::kOverspeed);
    assert(speedPidTrace(0,saved) && saved.cause==SpeedTraceCause::Persistent);
    cruise();
    assert(step(1.8f,1.6f).mode==Mode::kNormal);
    assert(step(2.f,1.6f).brakePercent>0);
    cruise();
    step(1.8f,1.6f);
    assert(step(1.7f,1.6f,false).mode==Mode::kOverspeed);
    cruise();
    step(1.8f,1.6f);
    assert(step(1.7f,1.55f).mode==Mode::kOverspeed);
    // A tighter hys still forces full mode below the brake threshold.
    assert(speedPidSetOverspeedReleaseHysteresisMps(.05f));
    float initial=cruise();
    for (int i=0;i<2;++i) {
        auto peak=step(1.8f,1.6f);
        assert(peak.mode==Mode::kOverspeed && peak.brakePercent==0 && peak.iTerm==0);
        initial*=.5f;
        assert(recover()==initial);
    }
    for (int i=0;i<5;++i) {
        cruise();
        assert(step(1.8f,1.6f,i!=0).mode==Mode::kOverspeed);
        if (i==1) step(1.59f,1.6f,false); // stale Hall during hold
        if (i==2) step(1.59f,1.59f); // changed demand
        if (i==3) assert(step(2.f,1.6f).brakePercent>0);
        if (i==4) for (int j=0;j<12;++j) step(1.62f,1.6f);
        assert(recover()==0);
    }
    speedPidReset();
    assert(speedPidSetOverspeedReleaseHysteresisMps(.30f));
    assert(speedPidSetThrottleBaseAtMaxSpeedPercent(55));
    fprintf(stderr,"PASS: overspeed, feedback, trace retention and four field profiles\n");
}
