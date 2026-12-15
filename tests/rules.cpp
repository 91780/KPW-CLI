#include "game.hpp"
#include <algorithm>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
using namespace kpw;
static void check(bool b, const char* text) { if(!b) throw std::runtime_error(text); }
static Game board(Phase phase=Phase::Play) {
    Game g(99); g.phase=phase; g.actor=0; g.first=0; g.turn=5;g.round=2;
    g.p[0].heroes={{Hero::Warrior,true,0},{Hero::Wizard,true,0}};
    g.p[1].heroes={{Hero::Priest,true,0},{Hero::Scientist,true,0}};
    return g;
}
static int fromDeck(Game& g,Kind k) {
    auto i=std::find_if(g.deck.begin(),g.deck.end(),[&](int id){return g.cards[id].kind==k;});
    if(i==g.deck.end()) throw std::runtime_error("测试夹具找不到牌");
    int id=*i;g.deck.erase(i); return id;
}
static int to(Game& g,Kind k,std::vector<int>& zone) {int id=fromDeck(g,k);zone.push_back(id);return id;}
static int hand(Game& g,int p,Kind k) {return to(g,k,g.p[p].hand);}
static int prot(Game& g,int p,Kind k) {return to(g,k,g.p[p].protection);}
static std::string id(int x) {return std::to_string(x);}
static void ok(Game& g,int p,const std::string& line) {
    auto r=g.act(p,line);if(!r.ok)throw std::runtime_error(line+": "+r.message);
}
static void bad(Game& g,int p,const std::string& s) { const auto original=g.view(p); check(!g.act(p,s).ok,"invalid command committed");check(g.view(p)==original,"invalid command changed view");}
static void ready(Game& g,int n=3) {for(int i=0;i<n;++i){hand(g,0,Kind::Attack1);hand(g,1,Kind::Attack2);}}
int main() {
    using Test=std::pair<const char*,std::function<void()>>;
    std::vector<Test> tests{
    {"75 cards; initial mine fills a draw slot",[]{
        Game g;check(g.deck.size()==75,"deck count");
        int mine=fromDeck(g,Kind::Mine); g.deck.push_back(mine);
        ok(g,0,"heroes warrior wizard");ok(g,1,"heroes priest scientist");ok(g,0,"start");
        check(g.deck.size()==65 && g.p[0].hand.size()+g.p[1].hand.size()+g.discard.size()==10,"deal did not count mine");
        check(g.p[0].hp+g.p[1].hp==240-15*static_cast<int>(g.discard.size()),"mine damage");
    }},
    {"ordinary defense: 35 -> 45 -> 55",[]{
        auto g=board(); ready(g,1);
        int a=hand(g,0,Kind::Attack3),d=hand(g,1,Kind::Defense2);g.p[1].hp=60;
        ok(g,0,"final "+id(a)); check(g.p[1].hp==35,"attack 25");
        ok(g,1,"final "+id(d));check(g.p[1].hp==55,"defense recovery");
    }},
    {"Warrior 3 and double: 110 attack, 10 self",[]{
        auto g=board();ready(g,1);g.p[0].hp=80;
        int a=hand(g,0,Kind::Attack2),b=hand(g,0,Kind::Attack3),c=hand(g,0,Kind::Dual2);
        int s=hand(g,0,Kind::Skill3),d=hand(g,0,Kind::Double);
        std::string picks=id(a)+" "+id(b)+" "+id(c)+" "+id(d);
        bad(g,0,"final "+picks);ok(g,0,"final "+picks+" "+id(s)+":1");
        check(g.p[0].hp==70&&g.p[1].hp==10,"Warrior 3 cannot upgrade damage");
    }},
    {"Steal pays last hand then receives card; empty victim ends round",[]{
        for(bool last:{false,true}){
            auto g=board();int s=hand(g,0,Kind::Steal),c=hand(g,0,Kind::Defense1);
            int b=hand(g,1,Kind::Attack3);
            if(!last)hand(g,1,Kind::Attack2);
            g.cards[b].revealed=true;
            ok(g,0,"use "+id(s)+" "+id(c)+" "+id(b));
            check(g.inHand(0,b),"momentary empty hand broke steal");
            check((g.phase==Phase::Cleanup)==last,"empty victim check");
            if(last)check(g.nextFirst==0,"next first after theft");
        }
    }},
    {"stolen 8848 blows up now",[]{
        auto g=board();ready(g,1); int s=hand(g,0,Kind::Steal),c=hand(g,0,Kind::Defense1),b=hand(g,1,Kind::Bomb8848);
        g.cards[b].revealed=true;g.p[0].hp=60;
        ok(g,0,"use "+id(s)+" "+id(c)+" "+id(b));
        check(g.p[0].hp==40&&!g.owns(0,b)&&g.discard.back()==b,"instant bomb");
    }},
    {"KPW-143: active 8848 waits for final or magic turn end",[]{
        for(bool magic:{false,true}) {
            auto g=board();ready(g,1);int b=hand(g,0,Kind::Bomb8848),a=hand(g,0,magic?Kind::Pill:Kind::Attack2);
            g.p[0].lastStolenTurn=4;g.p[1].hp=40;g.p[1].shield=1;
            // Do not let a subsequent draw of Mine alter the shield assertion.
            if(magic) std::stable_partition(g.deck.begin(),g.deck.end(),[&](int x){return g.cards[x].kind==Kind::Mine;});
            ok(g,0,"use "+id(b));
            check(g.p[1].hp==40&&g.p[1].shield==1&&g.p[0].pending8848==15,"8848 prematurely settled");
            if(magic) {ok(g,0,"use "+id(a)+" single");check(g.p[1].shield==1,"magic management prematurely settled");ok(g,0,"magicdone");}
            else ok(g,0,"final "+id(a));
            check(g.p[1].hp==40&&g.p[1].shield==0&&!g.p[0].pending8848,"group shield or magic settlement");
        }
    }},
    {"Magic draw Pearl; gives a card, hand limit and protection",[]{
        auto g=board(Phase::Draw);ready(g,2);g.magicTarget=1;g.magicRound=g.round;
        int pearl=prot(g,1,Kind::Pearl),pick=to(g,Kind::Defense2,g.discard);
        ok(g,1,"use "+id(pearl)+" "+id(pick));
        check(g.p[1].handLimit==6&&g.owns(1,pick)&&g.protectLimit(1)==3&&g.nextProtectLimit(1)==3,"Pearl bonus");
    }},
    {"Copy persists in protection and reverts in discard",[]{
        auto g=board();ready(g,1);int copy=hand(g,0,Kind::Copy),target=g.p[0].hand.front();
        ok(g,0,"use "+id(copy)+" "+id(target));ok(g,0,"move "+id(copy));ok(g,0,"move "+id(copy));
        check(g.cards[copy].kind==Kind::Attack1,"copy lost on move");
        ok(g,0,"final "+id(copy));
        check(g.owns(0,target)&&g.cards[copy].kind==Kind::Copy&&g.discard.back()==copy,"copy starting card or discard");
    }},
    {"Temporary priest survives rounds; skill card consumed under restriction",[]{
        auto g=board();ready(g,1);int egg=hand(g,0,Kind::Eggplant),s=hand(g,0,Kind::Skill2);g.p[0].hp=50;
        int a=hand(g,0,Kind::Defense1),pill=hand(g,1,Kind::Pill),block=hand(g,1,Kind::Skill3);
        std::stable_partition(g.deck.begin(),g.deck.end(),[&](int x){return g.cards[x].kind==Kind::Mine;});
        ok(g,0,"use "+id(egg)+" 1");
        check(g.p[0].heroes.back().hero==Hero::Priest,"temporary priest");
        bad(g,0,"sacrifice 3");
        ok(g,0,"move "+id(s));ok(g,0,"final "+id(a));
        g.p[0].hp=50;
        ok(g,1,"skill "+id(block)+" 2");ok(g,1,"use "+id(pill)+" single");ok(g,1,"magicdone");
        check(g.phase==Phase::Draw&&g.p[0].heroes.back().alive&&g.owns(0,s),"did not survive magic round change");
        ok(g,0,"done");ok(g,1,"done");
        ok(g,0,"skill "+id(s)+" 3");
        check(g.p[0].hp==50&&!g.p[0].heroes.back().alive&&!g.p[0].blockSkill,"blocked skill must consume");
    }},
    {"Delayed card can be taken from discard; sacrifice still upgrades effect",[]{
        auto g=board();ready(g,1);int a=hand(g,0,Kind::Attack2),d=hand(g,0,Kind::Delay),f=hand(g,0,Kind::Defense1);
        g.p[0].hp=50;g.p[1].hp=80;
        ok(g,0,"final "+id(a)+" "+id(d));
        check(g.p[1].hp==80&&!g.p[0].delayed.empty(),"attack did not suspend");
        g.discard.erase(std::find(g.discard.begin(),g.discard.end(),a));g.p[1].hand.push_back(a);
        // Keep the state equivalent to having moved back to A's turn.
        g.actor=0;++g.turn;ok(g,0,"sacrifice 1");ok(g,0,"final "+id(f));
        check(g.p[1].hp==50,"warrior sacrifice didn't upgrade delayed attack");
    }},
    {"Guess before delayed attack; guessed level not leaked",[]{
        auto g=board();ready(g,2);int a=hand(g,0,Kind::Attack3),d=hand(g,0,Kind::Delay);
        g.p[0].hp=80;g.p[1].guessReady=true;
        ok(g,0,"final "+id(a)+" "+id(d));check(g.phase==Phase::Guess
            &&g.view(1).find("待猜牌类别：攻击")!=std::string::npos
            &&g.view(1).find("攻击三级")==std::string::npos,"guess exposes level or missing prompt");
        ok(g,1,"guess 3");
        check(g.p[0].hp==40&&g.p[1].hp==120&&!g.p[1].guessReady,"guess or delay");
    }},
    {"Warrior 2 reveal leaves protection and newly obtained identities unchanged",[]{
        auto g=board();ready(g,1);int s=hand(g,0,Kind::Skill2),f=hand(g,1,Kind::Defense1),h=prot(g,1,Kind::Attack3);
        ok(g,0,"skill "+id(s)+" 1");
        check(g.cards[f].revealed&&!g.cards[h].revealed,"revealed wrong cards");
        g.actor=1;ok(g,1,"move "+id(f));ok(g,1,"move "+id(f));
        check(g.cards[f].revealed&&!g.cards[h].revealed,"move changed revelation");
    }},
    {"KPW-147: replay keeps original hero upgrade and double",[]{
        auto g=board(); ready(g,1);g.p[0].hp=g.p[1].hp=100;
        int a=hand(g,0,Kind::Attack2),s=hand(g,0,Kind::Skill1),d=hand(g,0,Kind::Double);
        int r=hand(g,1,Kind::Skill2);
        ok(g,0,"final "+id(a)+" "+id(s)+":1 "+id(d));check(g.p[1].hp==40,"original final not 60");
        ok(g,1,"skill "+id(r)+" 2");check(g.p[0].hp==40&&g.p[1].hp==100,"replay lost warrior or multiplier");
    }},
    {"KPW-141: server arrives adjustment first; confirmed player enters with 6",[]{
        auto g=board(Phase::Draw);ready(g,2);for(int i=0;i<3;i++)hand(g,0,Kind::Defense1);
        int f=prot(g,0,Kind::Attack3);prot(g,0,Kind::Defense2);
        g.p[0].optionalDiscard=true;ok(g,0,"done");
        auto alt=g;ok(alt,1,"done");bad(alt,0,"drawmove "+id(f));
        ok(g,0,"drawmove "+id(f));check(g.p[0].drawDone,"first confirmation lost");
        ok(g,1,"done");check(g.phase==Phase::Play&&g.p[0].hand.size()==6&&g.p[0].protection.size()==1,"forced back to five");
    }},
    {"KPW-142: Pearl + Pill code damage and still finally attack",[]{
        auto g=board();ready(g,1);int pearl=hand(g,0,Kind::Pearl),pill=hand(g,0,Kind::Pill),a=hand(g,0,Kind::Attack2);
        g.p[1].hp=100;g.p[1].shield=1;
        ok(g,0,"use "+id(pill));check(g.phase==Phase::OfferCombo&&g.owns(0,pearl),"did not offer combo before consumption");
        ok(g,0,"combo yes");check(g.phase==Phase::Play&&g.p[1].hp==50&&g.p[1].shield==1&&g.protectLimit(0)==2,"combo code damage and no original effects");
        ok(g,0,"final "+id(a));check(g.p[1].shield==0,"final did not occur");
    }},
    {"KPW-144: wizard heals 15+10 only",[]{
        auto g=board();ready(g,2);int s=hand(g,0,Kind::Skill1),a=hand(g,0,Kind::Attack2),
                 b=hand(g,1,Kind::Dual3),next=g.p[0].hand.front();g.p[0].hp=80;g.p[1].hp=100;
        ok(g,0,"skill "+id(s)+" 2");ok(g,0,"final "+id(a));
        check(g.p[0].hp==80&&g.p[1].hp==85,"wizard healed immediately");
        ok(g,1,"final "+id(b));check(g.p[0].hp==80&&g.p[1].hp==75,"wizard did not count 15+10");
        ok(g,0,"final "+id(next));check(g.p[0].hp==80&&g.p[1].hp==65,"wizard included another turn");
    }},
    {"KPW-145: Warrior 3 does not use up scientist lock",[]{
        auto g=board();ready(g,1);int s=hand(g,0,Kind::Skill3),w=hand(g,0,Kind::Skill2),
            a=hand(g,0,Kind::Attack2),b=hand(g,0,Kind::Attack3),c=hand(g,0,Kind::Dual2),d=hand(g,1,Kind::Defense2);
        g.p[0].blockSkill=true;
        ok(g,0,"final "+id(s)+":1 "+id(a)+" "+id(b)+" "+id(c));check(g.p[0].blockSkill,"Warrior 3 consumed restriction");
        ok(g,1,"final "+id(d));int first=g.p[0].hp,second=g.p[1].hp;
        ok(g,0,"skill "+id(w)+" 2");
        check(!g.p[0].blockSkill&&g.p[0].hp==first&&g.p[1].hp==second,"wizard skill bypassed restriction");
    }},
    {"KPW-146: only 8848 play/discard, and effect cap across stages",[]{
        for(std::string cmd:{"use ","discard "}) {
            auto g=board();int b=hand(g,0,Kind::Bomb8848);hand(g,1,Kind::Attack2);
            check(g.hasLegal(0)&&!g.canFinal(0),"only 8848 is a legal action");
            ok(g,0,cmd+id(b));check(g.p[1].hp==120&&g.phase==Phase::Cleanup,"only 8848 did not clean up");
        }
        auto g=board();ready(g,1);int half=hand(g,0,Kind::Half),d=hand(g,0,Kind::Double),a=g.p[0].hand.front();
        ok(g,0,"use "+id(half));bad(g,0,"final "+id(a)+" "+id(d));ok(g,0,"final "+id(a));
    }},
    {"Draw extra when deck holds one card, take mystery discard as extra",[]{
        auto g=board(Phase::Draw);int t=hand(g,0,Kind::DrawMore);g.cards[t].freshRound=g.round;
        int last=fromDeck(g,Kind::Attack1),prize=fromDeck(g,Kind::Pearl);
        // Move every other physical card to fixed protection for fixture only; random discard has just Pearl.
        while(!g.deck.empty()){g.p[1].protection.push_back(g.deck.back());g.deck.pop_back();}
        g.deck.push_back(last);g.discard.push_back(prize);
        ok(g,0,"use "+id(t));
        check(g.deck.empty()&&g.owns(0,last)&&g.owns(0,prize)&&g.p[0].handLimit==6,"last-deck-card scenario");
    }},
    {"Mystery action does not reveal other hand through prompts or errors",[]{
        auto g=board();int s=hand(g,0,Kind::Steal),a=hand(g,0,Kind::Attack1),secret=hand(g,1,Kind::Dual3);
        const auto v=g.view(0);check(v.find("双向攻击三级")==std::string::npos,"private hand leaked");
        bad(g,0,"use "+id(s)+" "+id(a)+" "+id(secret));
        check(g.view(0)==v,"invalid identifier reveals data");
    }},
    {"Draw Pearl opens discard only as private required selection",[]{
        auto g=board(Phase::Draw);ready(g,1);g.magicTarget=1;g.magicRound=g.round;
        int pearl=prot(g,1,Kind::Pearl),pick=to(g,Kind::Defense2,g.discard);
        check(g.view(1).find("防守二级")==std::string::npos,"open discarded card before Pearl action");
        ok(g,1,"use "+id(pearl));
        check(g.view(1).find("防守二级")!=std::string::npos&&g.view(0).find("防守二级")==std::string::npos,"discard view permissions");
        bad(g,0,"pearltake "+id(pick));bad(g,1,"pearltake "+id(pearl));bad(g,1,"done");
        ok(g,1,"pearltake "+id(pick));
        check(g.phase==Phase::Draw&&g.owns(1,pick)&&g.protectLimit(1)==3&&g.p[1].handLimit==6,"Pearl selection didn't finish");
    }},
    {"Fresh DrawMore may continue from discard after deck has reached zero",[]{
        auto g=board(Phase::Draw);int t=hand(g,0,Kind::DrawMore);g.cards[t].freshRound=g.round;
        int last=fromDeck(g,Kind::Attack1),chain=fromDeck(g,Kind::DrawMore);
        while(!g.deck.empty()){g.p[1].protection.push_back(g.deck.back());g.deck.pop_back();}
        g.deck.push_back(last);g.discard.push_back(chain);
        ok(g,0,"use "+id(t));check(g.deck.empty()&&g.owns(0,chain),"fresh DrawMore from discard");
        ok(g,0,"use "+id(chain));check(g.p[0].handLimit==7&&!g.owns(0,chain),"discard continuation on deck zero");
    }},
    {"Scientist restores shield consumed by an old final, redirects full damage",[]{
        auto g=board();ready(g,1);int a=hand(g,0,Kind::Attack3),s=hand(g,1,Kind::Skill2);
        g.p[1].shield=1;
        ok(g,0,"final "+id(a));check(g.p[1].shield==0&&g.p[1].hp==120,"shield not consumed");
        ok(g,1,"skill "+id(s)+" 2");
        check(g.p[1].shield==1&&g.p[0].hp==95&&g.p[1].hp==120,"replay restore shield");
    }},
    {"Scientist cannot undo the independent healing used this turn",[]{
        auto g=board();ready(g,1);int a=hand(g,0,Kind::Attack2),s1=hand(g,1,Kind::Skill2),s2=hand(g,1,Kind::Skill2);
        g.p[0].hp=80;g.p[1].hp=70;
        ok(g,0,"final "+id(a));check(g.p[1].hp==55,"expected initial loss");
        ok(g,1,"skill "+id(s1)+" 1");check(g.p[1].hp==90,"healing before replay");
        ok(g,1,"skill "+id(s2)+" 2");check(g.p[0].hp==65&&g.p[1].hp==105,"replay discarded unrelated healing");
    }},
    {"An old delayed attack and new defense are both selectable for one guess",[]{
        auto g=board();ready(g,2);
        int a=hand(g,0,Kind::Attack3),d=hand(g,0,Kind::Delay),f=hand(g,0,Kind::Defense1),s=hand(g,1,Kind::Skill1);
        g.p[0].hp=80;ok(g,0,"final "+id(a)+" "+id(d));
        ok(g,1,"skill "+id(s)+" 2");ok(g,1,"final "+id(g.p[1].hand.front()));
        ok(g,0,"final "+id(f));
        check(g.phase==Phase::ChooseGuess&&g.pending.guessChoices.size()==2&&g.pending.guessChoices[0]==Kind::Attack3&&g.pending.guessChoices[1]==Kind::Defense1,"old/new allowed candidates");
        ok(g,0,"choose 1");ok(g,1,"guess 3");
        check(g.p[1].hp==95&&!g.p[1].guessReady,"old attack settles after one guess");
    }},
    {"Preview does not commit HP or cards; it validates actual final inputs",[]{
        auto g=board();ready(g,1);int a=hand(g,0,Kind::Attack3),d=hand(g,0,Kind::Defense2);
        auto before=g.view(0);
        auto r=g.act(0,"preview "+id(a));check(r.ok&&r.message.find("95")!=std::string::npos,"preview HP");
        check(g.view(0)==before&&g.owns(0,a)&&g.p[1].hp==120,"preview changed real state");
        bad(g,0,"preview "+id(a)+" "+id(d));
        ok(g,0,"final "+id(a));check(g.p[1].hp==95,"actual final not matching preview");
    }},
    {"Draw-voted overtime retains protection and scheduled effects",[]{
        auto g=board();ready(g,1);int held=prot(g,0,Kind::Attack3);
        g.p[0].delayed={{Kind::Attack2}};
        while(g.deck.size()>6){g.discard.push_back(g.deck.back());g.deck.pop_back();}
        g.beginCleanup(1);ok(g,0,"done");ok(g,1,"done");
        check(g.phase==Phase::DuelVote,"deck exhaustion did not offer voting");
        ok(g,0,"vote extra");ok(g,1,"vote extra");
        for(int i=0;i<3;i++){ok(g,0,"rps rock");ok(g,1,"rps scissors");}
        ok(g,0,"extra 25 15");
        check(g.phase==Phase::Draw&&g.first==1&&g.deck.size()==5&&g.owns(0,held)
              &&g.p[0].delayed.size()==1,"overtime lost earlier game state or used wrong supply");
    }},
    {"Standalone healing does not reduce Revenge's previous attack",[]{
        auto g=board(); ready(g,1);g.p[1].hp=60;
        int a=hand(g,0,Kind::Attack3),s=hand(g,1,Kind::Skill2),r=hand(g,1,Kind::Revenge),
            f=hand(g,1,Kind::Defense1);
        ok(g,0,"final "+id(a));
        ok(g,1,"skill "+id(s)+" 1");check(g.p[1].hp==70,"independent recovery from 35 to 70");
        ok(g,1,"use "+id(r));ok(g,1,"final "+id(f));
        check(g.p[0].hp==95,"independent recovery reduced Revenge");
    }},
    {"Cannot confirm cleanup with expiring third protection slot occupied",[]{
        auto g=board();ready(g,1);g.p[0].pearlUntil={g.round};
        prot(g,0,Kind::Attack3);prot(g,0,Kind::Defense2);int held=prot(g,0,Kind::Bomb8848);
        g.beginCleanup(1);bad(g,0,"done");
        ok(g,0,"move "+id(held));ok(g,0,"done");
        check(g.p[0].cleanupDone&&g.p[0].protection.size()==2,"cleanup did not respect expiring space");
    }},
    {"Warrior's skill 1 upgrades only the new attack, not the suspended one",[]{
        auto g=board();ready(g,1);
        int a=hand(g,0,Kind::Attack2),delay=hand(g,0,Kind::Delay),s=hand(g,0,Kind::Skill1),f=hand(g,1,Kind::Defense1);
        ok(g,0,"final "+id(a)+" "+id(delay));ok(g,1,"final "+id(f));
        ok(g,0,"final "+id(g.p[0].hand.front())+" "+id(s)+":1");
        check(g.p[1].hp==85,"old 15 plus new 20");
    }},
    {"Scientist reverses both sides of a two-way attack before recalculating",[]{
        auto g=board();ready(g,1);g.p[0].hp=80;g.p[1].hp=70;
        int a=hand(g,0,Kind::Dual3),r=hand(g,1,Kind::Skill2);
        ok(g,0,"final "+id(a));check(g.p[0].hp==70&&g.p[1].hp==45,"original dual attack");
        ok(g,1,"skill "+id(r)+" 2");
        check(g.p[0].hp==55&&g.p[1].hp==60,"reversed dual attack");
    }},
    {"After the stolen 8848 explodes, the 40-HP player may sacrifice the original Priest",[]{
        auto g=board();ready(g,1);g.p[0].heroes[0].hero=Hero::Priest;g.p[0].hp=60;
        int s=hand(g,0,Kind::Steal),c=hand(g,0,Kind::Defense1),b=hand(g,1,Kind::Bomb8848),
            f=hand(g,0,Kind::Skill2);
        g.cards[b].revealed=true;
        bad(g,0,"sacrifice 1");ok(g,0,"use "+id(s)+" "+id(c)+" "+id(b));
        ok(g,0,"sacrifice 1");
        check(g.p[0].hp==40&&g.p[0].shield==3&&!g.p[0].heroes[0].alive,"sacrifice after bomb");
        bad(g,0,"skill "+id(f)+" 1");
    }},
    {"Round end cherry code damage decides, not mid-turn",[]{
        auto g=board();ready(g,1);g.p[1].hp=20;g.p[1].cherry=1;g.p[1].shield=2;
        g.beginCleanup(1);ok(g,0,"done");check(g.p[1].hp==20,"bomb early");
        ok(g,1,"done");check(g.finished()&&g.winner==0&&g.p[1].hp==-20&&g.p[1].shield==2,"round-end bomb");
    }}
    };
    int failures=0;
    for(const auto& t:tests) try {t.second();std::cout<<"PASS "<<t.first<<"\n";}
    catch(const std::exception& e){++failures;std::cerr<<"FAIL "<<t.first<<": "<<e.what()<<"\n";}
    std::cout<<tests.size()-static_cast<std::size_t>(failures)<<"/"<<tests.size()<<" passed\n";
    return failures?1:0;
}
