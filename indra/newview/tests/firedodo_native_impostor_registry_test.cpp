// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_impostor_registry.h"
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace impostor_registry_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool condition,const char* label) {
    ++checks; if(!condition) throw std::runtime_error(label);
}
static ImpostorRegistryUuid uuid(std::uint8_t tag) {
    ImpostorRegistryUuid value{}; value[0]=tag; value[7]=0x31; value[15]=0x93; return value;
}
static bool same(const ImpostorRegistryEntry& a,const ImpostorRegistryEntry& b) {
    return a.uuid==b.uuid && a.lifetimeCookie==b.lifetimeCookie && a.avatar==b.avatar &&
        a.resource==b.resource && a.generation==b.generation;
}
static void run()
{
    static_assert(!std::is_copy_constructible<NativeImpostorRegistry>::value,"registry copying would reuse native serials");
    static_assert(!std::is_move_constructible<NativeImpostorRegistry>::value,"registry ownership stays fixed across resets");
    NativeImpostorRegistry registry(2); auto a=uuid(1); const auto originalA=a; const auto b=uuid(2);
    check(registry.valid()&&registry.size()==0&&registry.limit()==2,"bounded registry starts empty without native or GL resources");
    check(!registry.find(a,71).valid(),"unobserved UUID/lifetime has no fabricated source identity");
    const auto absentDirty=registry.dirty(a,71),absentErase=registry.erase(a,71);
    check(absentDirty.status==ImpostorRegistryStatus::Absent&&!absentDirty.accepted()&&!absentDirty.hasRetired&&
        absentErase.status==ImpostorRegistryStatus::Absent&&!absentErase.hasRetired&&registry.size()==0,
        "dirty and erase cannot register an unknown lifetime");
    const auto first=registry.observe(a,71);
    check(first.status==ImpostorRegistryStatus::Inserted&&first.accepted()&&first.current.valid()&&!first.hasRetired&&registry.size()==1,
        "first exact UUID observation allocates a native incarnation");
    check(first.current.avatar<first.current.resource&&first.current.resource<first.current.generation&&
        first.current.avatar!=71&&first.current.resource!=71&&first.current.generation!=71,
        "avatar/resource/generation use monotonic serial IDs rather than the observed lifetime cookie");
    const auto again=registry.observe(a,71);
    check(again.status==ImpostorRegistryStatus::Observed&&again.accepted()&&!again.hasRetired&&same(again.current,first.current)&&registry.size()==1,
        "same UUID and lifetime observation is idempotent and does not advance generation");
    a.fill(0);
    check(same(registry.find(originalA,71),first.current)&&!registry.find(a,71).valid(),
        "registry owns every UUID byte independently of later mutation of the caller's key");
    a=originalA;
    const auto dirty=registry.dirty(a,71);
    check(dirty.status==ImpostorRegistryStatus::Dirtied&&dirty.accepted()&&dirty.hasRetired&&same(dirty.retired,first.current)&&
        dirty.current.avatar==first.current.avatar&&dirty.current.resource==first.current.resource&&dirty.current.generation>first.current.generation,
        "dirty reports the exact retired native generation and advances content while retaining its incarnation");
    check(same(registry.find(a,71),dirty.current),"find returns the current deep-owned generation for ticket validation");
    const auto staleDirty=registry.dirty(a,72),staleErase=registry.erase(a,72);
    check(staleDirty.status==ImpostorRegistryStatus::StaleLifetime&&!staleDirty.hasRetired&&
        staleErase.status==ImpostorRegistryStatus::StaleLifetime&&!staleErase.hasRetired&&same(registry.find(a,71),dirty.current),
        "wrong lifetime cannot dirty or erase a live native incarnation");
    const auto replacement=registry.observe(a,72);
    check(replacement.status==ImpostorRegistryStatus::Replaced&&replacement.accepted()&&replacement.hasRetired&&same(replacement.retired,dirty.current)&&
        replacement.current.avatar>dirty.current.generation&&replacement.current.resource>replacement.current.avatar&&
        replacement.current.generation>replacement.current.resource&&registry.size()==1,
        "same UUID with another lifetime retires the old incarnation and allocates fresh native avatar/resource identities");
    check(!registry.find(a,71).valid()&&same(registry.find(a,72),replacement.current),"old lifetime cannot find its replacement's ticket");
    const auto late=registry.erase(a,71);
    check(late.status==ImpostorRegistryStatus::StaleLifetime&&!late.hasRetired&&same(registry.find(a,72),replacement.current),
        "late old-avatar destruction cannot remove a replacement with the same UUID");
    const auto second=registry.observe(b,81);
    check(second.status==ImpostorRegistryStatus::Inserted&&second.current.avatar>replacement.current.generation&&registry.size()==2,
        "different full UUID uses an independent globally monotonic native incarnation");
    const auto full=registry.observe(uuid(3),91);
    check(full.status==ImpostorRegistryStatus::Full&&!full.accepted()&&!full.hasRetired&&registry.size()==2&&
        same(registry.find(a,72),replacement.current)&&same(registry.find(b,81),second.current),
        "capacity refusal is atomic and does not evict a live registry entry");
    const auto erased=registry.erase(b,81);
    check(erased.status==ImpostorRegistryStatus::Erased&&erased.accepted()&&erased.hasRetired&&same(erased.retired,second.current)&&
        !erased.current.valid()&&!registry.find(b,81).valid()&&registry.size()==1,
        "erase returns explicit old native IDs without leaving a lookup or hidden tombstone");
    const auto third=registry.observe(uuid(3),91);
    check(third.status==ImpostorRegistryStatus::Inserted&&third.current.avatar==second.current.generation+1&&registry.size()==2,
        "erased slot is reusable but a rejected full request neither consumes nor rewinds native IDs");
    auto reset=registry.reset();
    check(reset.count==2&&same(reset.retired[0],replacement.current)&&same(reset.retired[1],third.current)&&registry.size()==0&&
        !registry.find(a,72).valid()&&!registry.find(uuid(3),91).valid(),
        "all-target reset returns every retired native incarnation and clears exact lookups");
    const auto afterReset=registry.observe(a,72);
    check(afterReset.status==ImpostorRegistryStatus::Inserted&&afterReset.current.avatar>third.current.generation&&
        afterReset.current.resource!=replacement.current.resource&&afterReset.current.generation>replacement.current.generation,
        "reset never reuses native IDs even if UUID and lifetime cookie are unchanged");
    reset.retired[0]={};
    check(same(registry.find(a,72),afterReset.current),"mutating returned retirement records cannot change current registry ownership");
    registry.reset(); check(registry.reset().count==0&&registry.size()==0,"empty repeated reset returns no guessed retirements");

    // These unequal 128-bit UUIDs have identical XOR-of-halves digests.
    ImpostorRegistryUuid collisionA{},collisionB{}; collisionA[0]=1; collisionA[8]=2; collisionB[0]=4; collisionB[8]=7;
    check(collisionA!=collisionB&&static_cast<unsigned>(collisionA[0]^collisionA[8])==static_cast<unsigned>(collisionB[0]^collisionB[8]),
        "collision fixture proves full UUID equality is stronger than the viewer's 64-bit XOR digest");
    NativeImpostorRegistry exact(2); const auto left=exact.observe(collisionA,101),right=exact.observe(collisionB,101);
    check(left.current.valid()&&right.current.valid()&&left.current.avatar!=right.current.avatar&&left.current.resource!=right.current.resource&&
        same(exact.find(collisionA,101),left.current)&&same(exact.find(collisionB,101),right.current)&&exact.size()==2,
        "equal UUID digests and equal observation cookies coexist as independent native incarnations");
    const auto leftDirty=exact.dirty(collisionA,101);
    check(leftDirty.current.generation>right.current.generation&&same(exact.find(collisionB,101),right.current),
        "dirty generation is globally monotonic and cannot affect a digest-colliding UUID");
    check(exact.erase(collisionA,101).hasRetired&&same(exact.find(collisionB,101),right.current),"erasing a digest-colliding UUID leaves the other exact key alive");

    NativeImpostorRegistry invalidInputs(1); const ImpostorRegistryUuid nullUuid{};
    for(unsigned operation=0;operation<3;++operation) {
        const auto invoke=[&](const ImpostorRegistryUuid& key,std::uintptr_t cookie) {
            return operation==0?invalidInputs.observe(key,cookie):operation==1?invalidInputs.dirty(key,cookie):invalidInputs.erase(key,cookie);
        };
        const auto nullResult=invoke(nullUuid,1),zeroCookie=invoke(uuid(4),0);
        check(nullResult.status==ImpostorRegistryStatus::Invalid&&!nullResult.hasRetired&&zeroCookie.status==ImpostorRegistryStatus::Invalid&&
            !zeroCookie.hasRetired&&invalidInputs.size()==0,"null UUID and zero cookie reject atomically for observe/dirty/erase");
    }
    const auto firstValid=invalidInputs.observe(uuid(4),1);
    check(firstValid.current.avatar==1,"invalid requests allocate no serials and a cookie equal to an issued ID does not determine that ID");
    const auto sameCookie=invalidInputs.observe(uuid(4),1);
    check(same(sameCookie.current,firstValid.current),"an observation cookie's numeric coincidence with a native ID has no identity meaning");
    for(std::size_t limit:{std::size_t(0),impostorRegistryMaxEntries+1}) {
        NativeImpostorRegistry invalidBudget(limit);
        check(!invalidBudget.valid()&&invalidBudget.observe(uuid(5),7).status==ImpostorRegistryStatus::Invalid&&
            invalidBudget.dirty(uuid(5),7).status==ImpostorRegistryStatus::Invalid&&invalidBudget.erase(uuid(5),7).status==ImpostorRegistryStatus::Invalid&&
            !invalidBudget.find(uuid(5),7).valid()&&invalidBudget.reset().count==0,"zero and over-bound capacity reject without any native identity allocation");
    }
    NativeImpostorRegistry zeroSerial(1,0);
    check(!zeroSerial.valid()&&zeroSerial.observe(uuid(6),7).status==ImpostorRegistryStatus::Invalid,"zero serial-domain seed cannot issue the reserved zero ID");
    NativeImpostorRegistry exhausted(1,invalidCompletion-3); const auto final=exhausted.observe(uuid(6),7);
    check(final.current.valid()&&final.current.avatar==invalidCompletion-3&&final.current.generation==invalidCompletion-1,
        "last complete native incarnation stops before the reserved UINT64 maximum sentinel");
    const auto failedDirty=exhausted.dirty(uuid(6),7),failedReplace=exhausted.observe(uuid(6),8);
    check(failedDirty.status==ImpostorRegistryStatus::Exhausted&&!failedDirty.hasRetired&&failedReplace.status==ImpostorRegistryStatus::Exhausted&&
        !failedReplace.hasRetired&&same(exhausted.find(uuid(6),7),final.current)&&exhausted.size()==1,
        "serial exhaustion leaves generation and incarnation unchanged for dirty/replacement retries");
    const auto finalErase=exhausted.erase(uuid(6),7);
    check(finalErase.hasRetired&&same(finalErase.retired,final.current)&&exhausted.size()==0&&
        exhausted.observe(uuid(7),9).status==ImpostorRegistryStatus::Exhausted,"serial exhaustion still permits explicit retirement without wrapping into reused IDs");
    check(exhausted.reset().count==0&&exhausted.observe(uuid(7),9).status==ImpostorRegistryStatus::Exhausted,"reset cannot make an exhausted serial domain reusable");
    NativeImpostorRegistry partial(1,invalidCompletion-2);
    check(partial.observe(uuid(8),9).status==ImpostorRegistryStatus::Exhausted&&partial.size()==0,"insufficient room for all three incarnation IDs rejects before partial allocation");
    NativeImpostorRegistry maximal;
    for(std::size_t i=0;i<impostorRegistryMaxEntries;++i) {
        ImpostorRegistryUuid key{}; key[0]=static_cast<std::uint8_t>(i); key[1]=1;
        check(maximal.observe(key,i+1).current.valid(),"every admitted maximum-capacity exact key gets an independent incarnation");
    }
    const auto all=maximal.reset();
    check(all.count==impostorRegistryMaxEntries&&maximal.size()==0&&all.retired.front().valid()&&all.retired.back().valid(),
        "fixed retirement packet represents every entry at the bounded maximum without truncation");
    std::cout<<"[PASS] Native impostor registry CPU="<<checks<<" UUIDBytes=16 GLContexts=0 devices=0"<<std::endl;
}
}
int main() { impostor_registry_test::run(); return 0; }
