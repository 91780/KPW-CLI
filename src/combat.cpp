#include "game.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <set>
#include <utility>
namespace kpw {
namespace {
int combat_number(std::string_view s) {
    if (!s.empty() && s.front()=='#') s.remove_prefix(1);
    int value=0;
    if(s.empty()) throw std::runtime_error("需要有效牌号。");
    auto result=std::from_chars(s.data(),s.data()+s.size(),value);
    if(result.ec!=std::errc{} || result.ptr!=s.data()+s.size() || value<1) throw std::runtime_error("牌号格式错误。");
    return value;
}
int ceil_five(int v) { return v>=0 ? ((v+4)/5)*5 : (v/5)*5; }
}
namespace {
const char* category(Kind k) {
    return isDefense(k) ? "防守" : (k==Kind::Dual1 || k==Kind::Dual2 || k==Kind::Dual3) ? "双向攻击" : "攻击";
}
std::pair<int,int> attack_values(FinalCard f) {
    static const int base[]{10,15,25}, upgraded[]{20,30,40};
    static const int self[]{5,5,10}, self_up[]{5,10,15};
    const int level = rank(f.kind)-1, m=f.doubled?2:1;
    return {(f.upgraded?upgraded[level]:base[level])*m,
       (f.kind>=Kind::Dual1 && f.kind<=Kind::Dual3 ? (f.upgraded?self_up[level]:self[level]) : 0)*m};
}
void reduce_watch(Game& g,int victim,int amount) {
    auto& w=g.p[1-victim];
    if(w.wizardReady) w.wizardDamage=std::max(0,w.wizardDamage-amount);
}
}
void Game::heal(int who,int amount,std::string_view reason,std::string_view previewSource) {
    if(amount<=0) return;
    auto& q=p[who];
    const int actual=std::min(amount,std::max(0,maxHP-q.hp));
    q.hp+=actual;
    if(previewing) {
        const auto source=previewSource.empty()?reason:previewSource;
        const bool block=source.find("抵御")!=std::string_view::npos;
        notePreview(who,std::string(source)+(block?"：抵御 "+std::to_string(amount)+" 点伤害，补回 ":"：回复 ")
            +std::to_string(actual)+" 点 HP"+(actual<amount?"（受 HP 上限限制）。":"。"));
    }
    say(q.name+" "+std::string(reason)+"，回复 "+std::to_string(actual)+" 点 HP。");
}
void Game::setHP(int who,int amount,std::string_view reason) {
    const int before=p[who].hp;
    p[who].hp=std::min(amount,maxHP);
    if(previewing) notePreview(who,std::string(reason)+"：HP "+std::to_string(before)+" → "+std::to_string(p[who].hp)+"。");
    say(p[who].name+" "+std::string(reason)+"，HP 改为 "+std::to_string(p[who].hp)+"。");
}
void Game::hurt(int who,int amount,Damage type,std::string_view why) { hurtGroup({{who,amount,type}},why); }
void Game::hurtGroup(const std::vector<Strike>& damage,std::string_view why) {
    int shared[2]{};
    for(auto s:damage) if(s.amount>0) {
        if(s.type!=Damage::Code) shared[s.to]+=s.amount;
    }
    const auto source=[&](const Strike& s) { return s.source.empty()?why:std::string_view(s.source); };
    bool blocked[2]{};
    for(int i=0;i<2;++i) if(shared[i] && p[i].shield>0) {
        --p[i].shield; blocked[i]=true;
        if(previewing) {
            std::string pieces;
            for(const auto& s:damage) if(s.amount>0 && s.to==i && s.type!=Damage::Code) {
                if(!pieces.empty()) pieces+="、";
                pieces+=std::string(source(s))+" "+std::to_string(s.amount)+" 点";
            }
            notePreview(i,"牧师献祭：一次抵御 "+std::to_string(shared[i])+" 点伤害（"+pieces+"），不扣 HP。");
        }
        say(p[i].name+" 用一次牧师献祭抵御 "+std::to_string(shared[i])+" 点伤害。");
    }
    for(auto s:damage) if(s.amount>0 && !(blocked[s.to]&&s.type!=Damage::Code)) {
        auto& q=p[s.to];
        q.hp-=s.amount;
        if(previewing) notePreview(s.to,std::string(source(s))+"：伤害 "+std::to_string(s.amount)+" 点，扣 "+std::to_string(s.amount)+" 点 HP。");
        if(s.type==Damage::Attack) q.incomingAttack+=s.amount;
        if(s.type==Damage::Mechanic) q.incomingMechanic+=s.amount;
        auto& caster=p[1-s.to];
        // The final 1.2 rules exclude cherry bombs regardless of when they explode.
        if(caster.wizardReady && !(s.type==Damage::Code && why=="樱桃炸弹"))
            caster.wizardDamage+=s.amount;
        say(q.name+" "+std::string(why)+"，扣 "+std::to_string(s.amount)+" 点 HP。");
    }
}
void Game::resolveAuxDamage(int who) {
    auto& q=p[who];
    const int a=std::exchange(q.pendingRevenge,0), m=std::exchange(q.pending8848,0);
    hurtGroup({{1-who,a,Damage::Attack},{1-who,m,Damage::Mechanic}},"结算两败俱伤或8848");
}
void Game::finishWizard(int who) {
    p[who].incomingAttack=0;
    p[who].incomingMechanic=0;
    p[who].incomingAttackHealed=0;
    auto& caster=p[1-who];
    if(!caster.wizardReady) return;
    caster.wizardReady=false;
    heal(1-who,std::exchange(caster.wizardDamage,0),"巫师的1技能");
}
void Game::useHalf(int who) {
    auto& q=p[who];
    const int amount=std::max(0,q.incomingAttack-ceil_five((q.incomingAttack+1)/2));
    q.incomingAttack-=amount;
    reduce_watch(*this,who,amount);
    heal(who,amount,"效果半倍抵御");
}
void Game::usePriestGuard(int who) {
    auto& q=p[who]; const int amount=std::exchange(q.incomingAttack,0);
    reduce_watch(*this,who,amount);
    heal(who,amount,"牧师的3技能抵御");
    heal(who,amount,"牧师的3技能回复");
}
int Game::revengeAmount(int who) const {
    return std::max(0,p[who].incomingAttack-p[who].incomingAttackHealed);
}

void Game::submitFinal(int who,const std::vector<std::string>& args) {
    if(phase!=Phase::Play || who!=actor) throw std::runtime_error("现在不能提交最终出牌。");
    if(args.empty()) throw std::runtime_error("请指定至少一张攻击或防守牌。");
    struct Choice { int id,slot; Kind kind; };
    std::vector<Choice> choices;
    std::set<int> ids;
    std::set<Kind> unique;
    std::vector<FinalCard> base;
    int attack=0,defense=0,doubleCount=0,delayCount=0,warrior3=0;
    for(const auto& token:args) {
        const auto sep=token.find(':');
        const auto id=combat_number(std::string_view(token).substr(0,sep));
        if(!owns(who,id)||!ids.insert(id).second) throw std::runtime_error("牌不在你的手牌或保护位，或重复指定了同一张牌。");
        const auto kind=cards[id].kind;
        int slot=0;
        if(isSkill(kind)) {
            if(sep==std::string::npos) throw std::runtime_error("技能牌须指定英雄位置，例如 72:1。");
            slot=availableHero(who,std::to_string(combat_number(std::string_view(token).substr(sep+1))));
            const Hero h=p[who].heroes[slot-1].hero;
            const int r=rank(kind);
            if(!((h==Hero::Warrior&&(r==1||r==3))||(h==Hero::Priest&&r==1)))
                throw std::runtime_error("该英雄技能应在最终出牌前单独使用。");
            if(h==Hero::Warrior&&r==3) ++warrior3;
        } else {
            if(sep!=std::string::npos) throw std::runtime_error("只有技能牌可指定英雄。");
            if(!unique.insert(kind).second || p[who].playedKind[static_cast<std::size_t>(kind)])
                throw std::runtime_error("本回合不能再次打出同名牌。");
            if(isAttack(kind)) {++attack; base.push_back({kind});}
            else if(isDefense(kind)) {++defense; base.push_back({kind});}
            else if(kind==Kind::Double) ++doubleCount;
            else if(kind==Kind::Delay) ++delayCount;
            else throw std::runtime_error("该牌不能随最终出牌一起提交。");
        }
        choices.push_back({id,slot,kind});
    }
    if(!attack&&!defense) throw std::runtime_error("最终出牌必须有攻击或防守。");
    if((attack&&defense)||defense>1||attack>3||(attack>1&&!warrior3))
        throw std::runtime_error("只能打一张防守，或打一张攻击；战士的3技能可打最多三张不同的攻击。");
    if(doubleCount && (!attack || p[who].effectUsed)) throw std::runtime_error("效果二倍需要攻击，且每回合只可用一张效果牌。");
    for(auto c:choices) if(c.slot) {
        const auto h=p[who].heroes[c.slot-1].hero;
        if(rank(c.kind)==1 && ((h==Hero::Warrior&&!attack)||(h==Hero::Priest&&!defense)))
            throw std::runtime_error("指定的升级技能与这次最终出牌不匹配。");
    }
    bool warrior1=false,priest1=false,enable3=false;
    // Rank 3 must be processed before rank 1, even if entered last.
    for(int r:{3,1}) for(auto c:choices) if(c.slot&&rank(c.kind)==r) {
        const auto h=p[who].heroes[c.slot-1].hero;
        if(!p[who].heroes[c.slot-1].alive) throw std::runtime_error("同一名临时英雄只能使用一次。");
        if(consumeSkill(who,c.id,c.slot)) {
            if(r==3) enable3=true;
            else if(h==Hero::Warrior) warrior1=true;
            else priest1=true;
        }
    }
    if(attack>1&&!enable3) throw std::runtime_error("本次没有有效的战士的3技能。");
    for(auto c:choices) if(!c.slot) {
        p[who].playedKind[static_cast<std::size_t>(c.kind)]=true;
        useUp(who,c.id);
    }
    if(doubleCount) p[who].effectUsed=true;
    for(auto& c:base) {
        c.upgraded=isAttack(c.kind)?warrior1:priest1;
        c.doubled=doubleCount!=0;
    }
    pending={};
    pending.player=who;
    pending.oldCards=std::move(p[who].delayed);
    p[who].delayed.clear();
    pending.newCards=std::move(base);
    pending.delayNew=delayCount!=0;
    // U02: the old effects still resolve first, but the guessing target must be
    // a new attack/defense submitted in this second batch.
    for(auto c:pending.newCards) pending.guessChoices.push_back(c.kind);
    if(p[1-who].guessReady) {
        if(pending.guessChoices.size()==1) {pending.guessIndex=0; phase=Phase::Guess;}
        else phase=Phase::ChooseGuess;
        say("等待科学家的1技能猜牌。");
    } else settleFinal();
}
void Game::chooseGuess(int who,int index) {
    if(phase!=Phase::ChooseGuess||pending.player!=who||index<1||static_cast<std::size_t>(index)>pending.guessChoices.size())
        throw std::runtime_error("请选择本次要让对手猜的牌序号。");
    pending.guessIndex=index-1;
    phase=Phase::Guess;
    say("待猜牌的类型："+std::string(category(pending.guessChoices[pending.guessIndex]))+"。");
}
void Game::answerGuess(int who,int level) {
    if(phase!=Phase::Guess||pending.player!=1-who||pending.guessIndex<0||level<1||level>3)
        throw std::runtime_error("现在不能猜牌，或等级不在1至3之间。");
    p[who].guessReady=false;
    if(level==rank(pending.guessChoices[pending.guessIndex])) {
        const int before=p[1-who].hp;
        int target=ceil_five(before>=0?(before+1)/2:before/2);
        if(target>0&&target<10) target=10;
        setHP(1-who,target,"科学家的1技能猜中");
    } else say("科学家的1技能没有猜中。");
    settleFinal();
}
ReplayDelta Game::applyFinalCards(int who,const std::vector<FinalCard>& f,int auxAtt,int auxMech) {
    ReplayDelta res;
    std::vector<Strike> hits;
    auto commit=[&](bool withAux) {
        const int beforeHP[]{p[0].hp,p[1].hp}, beforeShield[]{p[0].shield,p[1].shield};
        std::array<int,2> hitsFromFinal{};
        for(auto hit:hits) hitsFromFinal[hit.to]+=hit.amount;
        if(withAux) {
            if(auxAtt) hits.push_back({1-who,auxAtt,Damage::Attack,previewing?"两败俱伤":""});
            if(auxMech) hits.push_back({1-who,auxMech,Damage::Mechanic,previewing?"8848":""});
        }
        hurtGroup(hits,"结算攻势");
        for(int i=0;i<2;++i) {
            if(!hitsFromFinal[i]) continue;
            const int hadAux = (i==1-who&&withAux)?auxAtt+auxMech:0;
            const int shieldUsed = beforeShield[i]-p[i].shield;
            // Where a shield also stops an independent effect, that effect still consumes
            // the shield if the final attack is later reversed.
            if(shieldUsed==0) {
                res.hp[i]+=p[i].hp-beforeHP[i]+hadAux;
                res.attack[i]+=hitsFromFinal[i];
            } else if(hadAux==0) res.shields[i]-=shieldUsed;
        }
        hits.clear();
        if(withAux) auxAtt=auxMech=0;
    };
    for(auto card:f) {
        if(isAttack(card.kind)) {
            const auto v=attack_values(card);
            std::string label;
            if(previewing) {
                label=info(card.kind).name;
                if(card.upgraded) label+="（升级）";
                if(card.doubled) label+="（效果二倍）";
            }
            hits.push_back({1-who,v.first,Damage::Attack,label});
            if(v.second) hits.push_back({who,v.second,Damage::Attack,previewing?label+"自伤":label});
        } else if(isDefense(card.kind)) {
            if(!hits.empty()) commit(true);
            auto& target=p[who];
            const int start=target.hp;
            const int r=rank(card.kind)-1;
            static const int guard[]{5,10,20}, guardUp[]{10,15,30};
            static const int restore[]{5,10,10}, restoreUp[]{10,15,20};
            const int capacity=card.upgraded?guardUp[r]:guard[r];
            const int stopped=std::min(capacity,target.incomingAttack+target.incomingMechanic);
            const int attacked=std::min(stopped,target.incomingAttack);
            target.incomingAttack-=attacked;
            res.restoredAttack[who]+=attacked;
            target.incomingMechanic-=stopped-attacked;
            reduce_watch(*this,who,stopped);
            const auto cardName=previewing?std::string(info(card.kind).name)+(card.upgraded?"（升级）":""):std::string{};
            if(!stopped && previewing) notePreview(who,cardName+"：没有可抵御的伤害。");
            heal(who,stopped,info(card.kind).name,previewing?cardName+"抵御":"");
            const int beforeHeal=target.hp;
            heal(who,card.upgraded?restoreUp[r]:restore[r],"防守牌额外回复",previewing?cardName+"额外回血":"");
            target.incomingAttackHealed+=target.hp-beforeHeal;
            res.hp[who]+=target.hp-start;
        }
    }
    commit(true);
    return res;
}
void Game::settleFinal() {
    const int who=pending.player;
    if(who<0||who>1) throw std::runtime_error("没有需要结算的最终出牌。");
    auto f=pending.oldCards;
    if(!pending.delayNew) f.insert(f.end(),pending.newCards.begin(),pending.newCards.end());
    if(pending.delayNew) p[who].delayed=pending.newCards;
    for(auto& c:f) if(isAttack(c.kind)&&p[who].warriorUntil>=round) c.upgraded=true;
    for(auto c:pending.oldCards) say("先前挂起的"+std::string(info(c.kind).name)+"现在结算。");
    for(auto c:pending.newCards)
        say(p[who].name+(pending.delayNew?" 挂起":" 打出")+std::string(info(c.kind).name)+"。");
    auto& q=p[who];
    const int auxAtt=std::exchange(q.pendingRevenge,0), auxMech=std::exchange(q.pending8848,0);
    const auto changes=applyFinalCards(who,f,auxAtt,auxMech);
    lastFinal[who]={who,std::move(f),changes,false};
    lastFinalTurn[who]=turn;
    pending={};
    phase=Phase::Play;
    endTurn(who);
}
void Game::replayFinal(int who) {
    auto& last=lastFinal[1-who];
    if(last.player!=1-who||lastFinalTurn[1-who]!=turn-1||last.redirected||last.cards.empty()) {
        say("科学家的2技能没有可重算的上一次最终出牌。");
        return;
    }
    last.redirected=true;
    for(int i=0;i<2;++i) {
        auto& q=p[i];
        const auto d=last.original.hp[i];
        const auto s=last.original.shields[i];
        if(d<0) heal(i,-d,"科学家的2技能撤销原伤害");
        else if(d>0) setHP(i,q.hp-d,"科学家的2技能撤销原回复");
        // Updating the injury ledger must not use the net HP change: an old defense
        // and a current attack may both have resolved in the same submission.
        const int attack=last.original.attack[i];
        q.incomingAttack=std::max(0,q.incomingAttack-attack);
        if(p[1-i].wizardCastTurn<=lastFinalTurn[1-who])
            reduce_watch(*this,i,attack);
        // A prior defender has already ended their turn. Do not revive a spent
        // incoming-attack window for them when undoing the old defense.
        q.shield-=s;
    }
    applyFinalCards(who,last.cards);
}
}
