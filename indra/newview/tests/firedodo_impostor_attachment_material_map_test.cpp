// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_attachment_material_map.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace material_map_test
{
using Map=firedodo_native::ImpostorAttachmentMaterialMap;
using Record=Map::Record;
using Ids=std::array<std::uint64_t,Map::maxDraws>;
unsigned checks=0;
void check(bool accepted,const char* message)
{
    ++checks;
    if(!accepted) throw std::runtime_error(message);
}
bool empty(const Record& value)
{ return !value.root && !value.faceMask && !value.alphaMask && !value.sourceOrdinal && !value.materialId; }
Ids ids(const Map& source)
{
    Ids result{};
    for(std::size_t at=0;at<source.drawCount();++at) result[at]=source.records()[at].materialId;
    return result;
}
Map completePair(bool masked0=false,bool masked1=false)
{
    Map result;
    check(result.configure(2,{{3,3}},{{masked0,masked1}}),"configure independent canonical roots");
    std::size_t ordinal=0;
    // Physical family order is independent of canonical root ordering.
    for(bool masked:{false,true}) for(std::size_t root=0;root<2;++root)
        if((root?masked1:masked0)==masked) {
            check(result.record(root,5u,masked,ordinal,11+ordinal*7),"own first and third TE faces together"); ++ordinal;
            check(result.record(root,2u,masked,ordinal,11+ordinal*7),"own disjoint middle TE face"); ++ordinal;
        }
    check(result.complete() && result.drawCount()==4 && !result.bound(),"complete partitions await immutable source binding");
    return result;
}
std::uint32_t mask(const Map& source)
{
    std::uint32_t bits=0;
    for(std::size_t at=0;at<source.drawCount();++at)
        if(source.records()[at].alphaMask) bits|=std::uint32_t(1)<<static_cast<unsigned>(at);
    return bits;
}
void validProfiles()
{
    for(bool a:{false,true}) for(bool b:{false,true}) {
        auto source=completePair(a,b);
        Record unresolved{9,9,true,9,9};
        check(!source.resolve(0,5,a,unresolved) && empty(unresolved),"complete unbound source cannot resolve a main material");
        const auto ownedIds=ids(source); const auto ownedMask=mask(source);
        check(source.bindSourceMaterials(ownedIds,4,ownedMask) && source.bound(),"exact final packet binds every actual source ordinal");
        check(source.matchesSourceMaterials(ownedIds,4,ownedMask),"retired source matches immutable material ownership");
        std::array<std::size_t,4> order{{0,1,2,3}};
        do {
            for(auto sourceOrdinal:order) {
                const auto& original=source.records()[sourceOrdinal];
                Record observed;
                check(source.resolve(original.root,original.faceMask,original.alphaMask,observed) &&
                    observed.sourceOrdinal==sourceOrdinal && observed.materialId==ownedIds[sourceOrdinal],
                    "reordered physical main draws resolve exact root-face ownership, never traversal order");
            }
        } while(std::next_permutation(order.begin(),order.end()));
        for(std::size_t root=0;root<2;++root) for(std::uint32_t requested=0;requested<9;++requested) {
            Record observed{9,9,true,9,9};
            const bool expected=requested==5 || requested==2;
            const bool accepted=source.resolve(root,requested,root?b:a,observed);
            check(accepted==expected && (accepted || empty(observed)),
                "main cannot split, merge, omit or add a certified exact source face partition");
        }
        Record observed{9,9,true,9,9};
        check(!source.resolve(2,5,a,observed) && empty(observed),"third root cannot alias a valid first-root material");
        check(!source.resolve(0,5,!a,observed) && empty(observed),"opposite shader family cannot alias an existing face partition");
    }
    for(bool masked:{false,true}) {
        Map source;
        check(source.configure(1,{{8,0}},{{masked,false}}),"single root supports eight TE faces");
        for(std::size_t at=0;at<8;++at)
            check(source.record(0,std::uint32_t(1)<<static_cast<unsigned>(at),masked,at,100+at),
                "maximum eight actual physical draws retain exact independent materials");
        check(source.complete() && source.bindSourceMaterials(ids(source),8,masked?255u:0u),"eight-draw full packet binds without narrowing legacy capacity");
    }
}
void invalidSetup()
{
    for(unsigned mutation=0;mutation<8;++mutation) {
        Map source; std::size_t count=1; std::array<std::size_t,2> faces{{2,0}}; std::array<bool,2> families{};
        switch(mutation) {
        case 0:count=0;break; case 1:count=3;break; case 2:faces[0]=0;break; case 3:faces[0]=9;break;
        case 4:faces[1]=1;break; case 5:families[1]=true;break; case 6:count=2;break; default:count=2;faces[1]=9;break;
        }
        check(!source.configure(count,faces,families) && !source.complete() && !source.bound(),"invalid root census never creates source ownership");
        check(!source.record(0,1,false,0,1),"failed setup cannot be repaired by a later physical draw");
    }
    Map source;
    check(!source.record(0,1,false,0,1),"recording before configuration poisons the association");
    check(!source.configure(1,{{1,0}},{}),"configuration cannot repair a prior invalid lifecycle");
    Map repeated;
    check(repeated.configure(1,{{1,0}},{}),"first configuration succeeds");
    check(!repeated.configure(1,{{1,0}},{}) && !repeated.record(0,1,false,0,1),"duplicate configuration is sticky failure");
}
void invalidPhysicalDraws()
{
    for(unsigned mutation=0;mutation<10;++mutation) {
        Map source;
        check(source.configure(2,{{2,1}},{{false,true}}),"mutation starts with independent configured families");
        std::size_t root=0,ordinal=0; std::uint32_t faces=1; bool masked=false; std::uint64_t material=10;
        switch(mutation) {
        case 0:root=2;break; case 1:faces=0;break; case 2:faces=4;break; case 3:faces=5;break;
        case 4:masked=true;break; case 5:ordinal=1;break; case 6:ordinal=8;break; case 7:material=0;break;
        case 8:
            check(source.record(0,1,false,0,9),"first face is physically owned before duplicate"); ordinal=1;break;
        default:
            check(source.record(1,1,true,0,9),"mask source may start only when no simple draw follows"); ordinal=1;break;
        }
        check(!source.record(root,faces,masked,ordinal,material) && !source.complete(),"foreign, changed, repeated or reordered physical source draw is rejected");
        check(!source.record(0,2,false,source.drawCount(),100),"physical association cannot recover after rejection");
    }
    for(std::uint64_t material:{9u,10u}) {
        Map source; check(source.configure(1,{{2,0}},{}),"configure two-source-ID mutation");
        check(source.record(0,1,false,0,10),"first material is a nonzero physical serial");
        check(!source.record(0,2,false,1,material),"reused or backwards physical material serial cannot alias another draw");
    }
    Map ninth; check(ninth.configure(2,{{8,1}},{}),"nine available faces still have eight-draw capacity");
    for(std::size_t at=0;at<8;++at)
        check(ninth.record(0,std::uint32_t(1)<<static_cast<unsigned>(at),false,at,at+1),"first eight physical draws are owned");
    check(!ninth.complete() && !ninth.record(1,1,false,8,9),"ninth physical draw fails instead of truncating the root census");
}
void bindingMutations()
{
    for(unsigned mutation=0;mutation<10;++mutation) {
        auto source=completePair(true,false); auto boundIds=ids(source); auto boundMask=mask(source); std::size_t count=4;
        switch(mutation) {
        case 0:std::swap(boundIds[0],boundIds[1]);break; case 1:std::swap(boundIds[1],boundIds[2]);break;
        case 2:boundIds[0]=0;break; case 3:++boundIds[2];break; case 4:boundIds[4]=99;break;
        case 5:count=3;break; case 6:count=5;break; case 7:boundMask^=1;break;
        case 8:boundMask|=1u<<7;break; default:boundIds[3]=boundIds[0];break;
        }
        check(!source.bindSourceMaterials(boundIds,count,boundMask) && !source.bound(),"changed packet order, family or material ID fails immutable binding");
        Record observed{9,9,true,9,9};
        check(!source.resolve(1,5,false,observed) && empty(observed),"a failed binding cannot expose a stale resolved material");
        check(!source.bindSourceMaterials(ids(source),4,mask(source)),"mismatched binding is sticky even if later corrected");
    }
    auto source=completePair(false,true); const auto original=ids(source); const auto bits=mask(source);
    check(source.bindSourceMaterials(original,4,bits),"valid packet binds before retired-lease mutation controls");
    for(std::size_t at=0;at<8;++at) {
        auto changed=original; ++changed[at];
        check(!source.matchesSourceMaterials(changed,4,bits),"every used material and every unused tail slot is independently bound");
    }
    check(!source.matchesSourceMaterials(original,3,bits) && !source.matchesSourceMaterials(original,5,bits) &&
        !source.matchesSourceMaterials(original,4,bits^1),"retired source census and physical family order remain part of the association");
    check(source.matchesSourceMaterials(original,4,bits) && source.bound(),"read-only failed retired comparison preserves the original immutable association");
    check(!source.record(0,1,false,4,100) && !source.bound(),"source mutation after binding poisons the association");
    auto duplicate=completePair(); const auto owned=ids(duplicate);
    check(duplicate.bindSourceMaterials(owned,4,0),"first bind succeeds");
    check(!duplicate.bindSourceMaterials(owned,4,0) && !duplicate.bound(),"second bind cannot replace or silently reuse an issued binding");
    Map missing; check(missing.configure(2,{{2,1}},{}),"configure missing-root-face fixture");
    check(missing.record(0,3,false,0,10),"one complete root does not imply complete attachment ownership");
    check(!missing.complete() && !missing.bindSourceMaterials(ids(missing),1,0),"binding a missing root rejects incomplete source coverage");
}
}
int main()
{
    try {
        material_map_test::validProfiles();
        material_map_test::invalidSetup();
        material_map_test::invalidPhysicalDraws();
        material_map_test::bindingMutations();
        std::cout<<"Impostor attachment material map CPU checks="<<material_map_test::checks<<" PASS\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"Impostor attachment material map FAIL: "<<error.what()<<'\n';
        return 1;
    }
}
