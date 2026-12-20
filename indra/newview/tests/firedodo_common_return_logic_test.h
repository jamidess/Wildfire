// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after require() in the standalone logic test.
inline void testCommonReturnOwnership()
{
    for (unsigned flags=0;flags<16;++flags)
        require(firedodo_bridge::commonReturnEnabled(flags&1,flags&2,flags&4,flags&8)==(flags==3),
            "common return requires opt-in and grouped presentation without incompatible probes");
    using Model=firedodo_bridge::CommonReturn;
    for (unsigned flags=0;flags<32;++flags)
        require(firedodo_bridge::commonReturnEnabled(flags&1,flags&2,flags&4,flags&8,flags&16)==
            ((flags&1) && (flags&2) && !(flags&8) && (!(flags&4) || (flags&16))),
            "combined acquire/return requires explicit opt-in and never permits split-ready");
    const Model::Generation a{2,17}, b{0,1007}, stale{2,16};
    for (unsigned consumed=0;consumed<=2;++consumed) for (bool success : {false,true})
    {
        firedodo_bridge::LivePairAcquire acquire;
        acquire.enabled=true;
        Model combined(11,1,a,b);
        require(acquire.begin(a.slot,b.slot,a.ready,b.ready) && combined.acquired(a) && combined.acquired(b),
            "shared wait records both acquisitions before any draw");
        if (consumed) require(combined.composited(a),"combined first draw");
        if (consumed==2) require(acquire.owns(b.slot,b.ready) && combined.composited(b),"reuse second without reacquisition");
        Model::Ticket ticket;
        require(combined.seal(99,2001,ticket) && ticket.mask==3,"cancelled neighbour stays in common barrier set");
        require(combined.commit(ticket,success)==success,"combined checked return");
        if (success)
        {
            acquire.released(a.slot,a.ready); acquire.released(b.slot,b.ready);
            unsigned extraSignals=0;
            require(acquire.finish([&](unsigned,std::uint64_t){ ++extraSignals; return true; }) && !extraSignals,
                "common return suppresses all independent cleanup signals");
        }
        else require(acquire.pending==3 && combined.pendingMask()==3 && combined.consumedPrefix()==consumed,
            "poison retains both acquisitions and consumed prefix; no independent cleanup retry");
    }
    unsigned cases=0;
    for (unsigned mask=0;mask<4;++mask) for (unsigned consumed=0;consumed<=2;++consumed)
    for (bool success : {false,true})
    {
        if ((consumed>=1 && !(mask&1)) || (consumed==2 && !(mask&2))) continue;
        Model model(11,++cases,a,b);
        Model::Ticket ticket, dependency;
        require(!model.canScheduleReuse(a) && !model.canScheduleReuse(b),"leases block early reuse");
        require(!model.acquired(stale),"stale generation acquisition rejected");
        if (mask&2) require(model.acquired(b),"second may be acquired before first");
        if (mask&1) require(model.acquired(a),"first acquisition accepted");
        if (mask&1) require(!model.acquired(a),"duplicate acquisition rejected");
        if (mask&2) require(!model.acquired(b),"duplicate second acquisition rejected");
        require(!model.composited(stale),"stale composite cannot advance consumed prefix");
        require(!model.composited(b),"second draw cannot precede first even if acquired");
        if (consumed) require(model.composited(a),"first draw recorded");
        if (consumed==2) require(model.composited(b),"second draw recorded");
        require(model.consumedPrefix()==consumed,"exact consumed prefix");
        if (mask) require(!model.seal(0,0,ticket),"nonempty return requires fence and value");
        require(model.seal(99,2001,ticket) && ticket.mask==mask,"seal exact acquired barrier set");
        require(!model.acquired(a) && !model.composited(a),"sealed membership cannot change");
        for (unsigned field=0;field<5;++field)
        {
            auto wrong=ticket;
            if(field==0) ++wrong.context; if(field==1) ++wrong.run;
            if(field==2) ++wrong.fence; if(field==3) ++wrong.value; if(field==4) wrong.mask^=1;
            require(!model.commit(wrong,true) && model.pendingMask()==mask &&
                    !model.canScheduleReuse(a),"foreign/stale/tampered ticket cannot release leases");
        }
        require(model.commit(ticket,success)==success,"commit follows checked signal status");
        require(model.consumedPrefix()==consumed,"return failure cannot erase consumed draws");
        require(model.pendingMask()==(success ? 0 : mask),"failed commit retains acquired ownership");
        require(model.canScheduleReuse(a)==success && model.canScheduleReuse(b)==success,
                "only closed scope permits scheduling reuse");
        for (unsigned i=0;i<2;++i)
        {
            require(model.dependency(i ? b : a,dependency)==(success && (mask&(1u<<i))),
                    "only acquired generations publish common dependency");
            if (dependency.mask) require(dependency.fence==99 && dependency.value==2001,
                                         "producer ready values never substitute for return timeline");
        }
        require(!model.dependency(stale,dependency) && !model.canScheduleReuse(stale),"stale reuse rejected");
        require(!model.commit(ticket,true),"duplicate commit or retry after poison rejected");
        model.poison();
        require(!model.canScheduleReuse(a) && !model.dependency(a,dependency),"context loss revokes scheduling");
        require(model.pendingMask()==(success ? 0 : mask),"context loss does not invent new acquired ownership");
    }
    Model empty(11,99,a,b); Model::Ticket emptyTicket;
    require(empty.seal(0,0,emptyTicket) && emptyTicket.mask==0 && emptyTicket.value==0 &&
            empty.commit(emptyTicket,true),"cancel before acquisition needs no GL signal");
    Model failedAcquire(11,100,a,b);
    require(failedAcquire.acquired(a) && failedAcquire.composited(a),"partial draw before acquire failure");
    failedAcquire.poison();
    require(failedAcquire.pendingMask()==1 && failedAcquire.consumedPrefix()==1 &&
            !failedAcquire.seal(99,2002,emptyTicket) && !failedAcquire.canScheduleReuse(b),
            "uncertain second acquire blocks all reuse without replaying first draw");
    Model invalid(0,1,a,b);
    require(invalid.phase()==Model::Phase::Poisoned,"invalid context starts poisoned");
    Model duplicate(1,1,a,a);
    require(duplicate.phase()==Model::Phase::Poisoned,"duplicate slot plan rejected");
    Model noRun(1,0,a,b), noReady(1,1,{2,0},b);
    require(noRun.phase()==Model::Phase::Poisoned && noReady.phase()==Model::Phase::Poisoned,
            "zero run or generation identity rejected");
    std::cout<<"[PASS] Common return ownership: "<<cases<<" mask/prefix/status cases, ticket identity, cancellation and terminal poison"<<std::endl;
}
