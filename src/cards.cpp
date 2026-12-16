#include "game.hpp"
#include <charconv>
#include <system_error>

namespace kpw {
namespace {
constexpr std::array<CardInfo,24> defs{{
    {"攻击一级",7,1}, {"攻击二级",6,2}, {"攻击三级",5,3},
    {"双向攻击一级",2,1}, {"双向攻击二级",2,2}, {"双向攻击三级",2,3},
    {"防守一级",5,1}, {"防守二级",4,2}, {"防守三级",3,3},
    {"效果二倍",5,0}, {"效果半倍",4,0},
    {"顺手牵羊",2,0}, {"8848",2,0}, {"偷子",3,0}, {"分身",2,0},
    {"变身茄子",2,0}, {"高ping战神",2,0}, {"两败俱伤",2,0},
    {"土豆地雷",2,0}, {"灵珠",1,0}, {"魔丸",1,0},
    {"1技能牌",4,1}, {"2技能牌",4,2}, {"3技能牌",3,3}
}};
constexpr std::array<const char*,4> heroes{{"战士","牧师","巫师","科学家"}};
}
const CardInfo& info(Kind c) { return defs.at(static_cast<std::size_t>(c)); }
const char* heroName(Hero h) { return heroes.at(static_cast<std::size_t>(h)); }
bool isAttack(Kind c) { return c>=Kind::Attack1 && c<=Kind::Dual3; }
bool isDefense(Kind c) { return c>=Kind::Defense1 && c<=Kind::Defense3; }
bool isSkill(Kind c) { return c>=Kind::Skill1 && c<=Kind::Skill3; }
bool freeDiscard(Kind c) {
    return c==Kind::Double || c==Kind::Half || c==Kind::Steal || c==Kind::Bomb8848 ||
           c==Kind::Eggplant || c==Kind::Delay;
}
int rank(Kind c) { return info(c).level; }
int readInt(std::string_view s,int lo,int hi) {
    int value=0;
    if(s.empty()) throw std::runtime_error("这里需要填写一个整数。");
    const auto res=std::from_chars(s.data(),s.data()+s.size(),value);
    if(res.ec!=std::errc{} || res.ptr!=s.data()+s.size() || value<lo || value>hi)
        throw std::runtime_error("这里需要填写 "+std::to_string(lo)+" 至 "+std::to_string(hi)+" 之间的整数。");
    return value;
}
Hero readHero(std::string_view s) {
    if(s=="warrior" || s=="战士") return Hero::Warrior;
    if(s=="priest" || s=="牧师") return Hero::Priest;
    if(s=="wizard" || s=="巫师") return Hero::Wizard;
    if(s=="scientist" || s=="科学家") return Hero::Scientist;
    throw std::runtime_error("没有这个英雄。可选战士、牧师、巫师、科学家。");
}
bool requireArgCount(const std::vector<std::string>& a, std::size_t lo, std::size_t hi) {
    if(a.size()<lo || a.size()>hi) throw std::runtime_error("指令参数数量不对。请查看当前界面的指令说明。");
    return true;
}
}
