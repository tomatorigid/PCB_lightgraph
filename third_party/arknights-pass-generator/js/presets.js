// ============================================================================
// HKR Studio (HIKARI STUDIO) - 角色占位符、图标徽章、方舟通行证 & 终末地配色预设
// 说明：以后要替换或新增角色图，只需把图片放进 assets/characters/ 目录，
// 然后在下面 CHARACTER_PRESETS 数组里修改 path 字段即可！
// ============================================================================

window.HKR_PRESETS = {
  EMBLEM_TYPES: [
    // 明日方舟：终末地 6 大职业
    { id: "ef_vanguard", group: "endfield", name: "先锋", en: "VANGUARD", path: "assets/professions/endfield_vanguard.png" },
    { id: "ef_guard", group: "endfield", name: "近卫", en: "GUARD", path: "assets/professions/endfield_guard.png" },
    { id: "ef_defender", group: "endfield", name: "重装", en: "DEFENDER", path: "assets/professions/endfield_defender.png" },
    { id: "ef_caster", group: "endfield", name: "术师", en: "CASTER", path: "assets/professions/endfield_caster.png" },
    { id: "ef_striker", group: "endfield", name: "突击", en: "STRIKER", path: "assets/professions/endfield_striker.png" },
    { id: "ef_supporter", group: "endfield", name: "辅助", en: "SUPPORTER", path: "assets/professions/endfield_supporter.png" },
    // 明日方舟 8 大职业
    { id: "vanguard", group: "arknights", name: "先锋", en: "VANGUARD", path: "assets/professions/class_vanguard.png" },
    { id: "guard", group: "arknights", name: "近卫", en: "GUARD", path: "assets/professions/class_guard.png" },
    { id: "defender", group: "arknights", name: "重装", en: "DEFENDER", path: "assets/professions/class_defender.png" },
    { id: "sniper", group: "arknights", name: "狙击", en: "SNIPER", path: "assets/professions/class_sniper.png" },
    { id: "caster", group: "arknights", name: "术师", en: "CASTER", path: "assets/professions/class_caster.png" },
    { id: "medic", group: "arknights", name: "医疗", en: "MEDIC", path: "assets/professions/class_medic.png" },
    { id: "supporter", group: "arknights", name: "辅助", en: "SUPPORTER", path: "assets/professions/class_supporter.png" },
    { id: "specialist", group: "arknights", name: "特种", en: "SPECIALIST", path: "assets/professions/class_specialist.png" }
  ],

  CHARACTER_PRESETS: [
    {
      id: "zhuang_fangyi",
      label: "庄方宜 · 武陵管代",
      path: "assets/characters/zhuang_fangyi.png?v=2",
      passDefaults: {
        brandVertical: "ENDFIELD  IND.",
        themeId: "wuling_teal",
        charName: "庄方宜",
        codename: "ZHUANG FANGYI",
        division: "HONGSHAN // WULING",
        serial: "EF-WL-0601",
        quote: "能咬牙坚持下来，就不算输。",
        qrText: "https://endfield.hypergryph.com/",
        emblem: "ef_caster"
      },
      badgeDefaults: {
        themeId: "endfield_light",
        name: "庄方宜",
        company: "宏山科学院 · 武陵科学发展区",
        jobTitle: "武陵管代 / 息壤负责天师",
        jobEn: "WULING ACTING ADMINISTRATOR",
        department: "武陵科考站 · 息壤项目组",
        staffId: "EF-WL-0601",
        motto: "人还在，那就什么都在。",
        qrText: "https://endfield.hypergryph.com/",
        emblem: "ef_caster"
      }
    }
  ],

  PASS_THEMES: [
    {
      id: "wuling_teal",
      name: "武陵青霆",
      gradStart: "#064E54",
      accent: "#0D8A86",
      gradEnd: "#2DD4BF",
      sheen: "#99F6E4",
      accentInk: "#FFFFFF",
      bg: "#F2F6F7",
      dark: "#0E1014",
      ink: "#0F172A"
    },
    {
      id: "rhodes_blue",
      name: "罗德岛经典蓝",
      gradStart: "#0B3D8C",
      accent: "#1677C8",
      gradEnd: "#38BDF8",
      sheen: "#BAE6FD",
      accentInk: "#FFFFFF",
      bg: "#F3F5F8",
      dark: "#0E1014",
      ink: "#111827"
    },
    {
      id: "starlight_violet",
      name: "星穹极光紫",
      gradStart: "#432874",
      accent: "#7E57A6",
      gradEnd: "#38BDF8",
      sheen: "#A5F3FC",
      accentInk: "#FFFFFF",
      bg: "#F4F3F8",
      dark: "#0E1014",
      ink: "#1E1B4B"
    },
    {
      id: "obsidian_ops",
      name: "暗夜特勤黑",
      gradStart: "#0F1218",
      accent: "#1E293B",
      gradEnd: "#0284C7",
      sheen: "#38BDF8",
      accentInk: "#FFFFFF",
      bg: "#F2F4F7",
      dark: "#090B0F",
      ink: "#111827"
    },
    {
      id: "crimson_ops",
      name: "深红特勤",
      gradStart: "#6B0F1A",
      accent: "#B91C1C",
      gradEnd: "#F59E0B",
      sheen: "#FDE68A",
      accentInk: "#FFFFFF",
      bg: "#F6F3F3",
      dark: "#0E1014",
      ink: "#18181B"
    },
    {
      id: "tactical_yellow",
      name: "干员曜黄",
      gradStart: "#92400E",
      accent: "#D97706",
      gradEnd: "#FACC15",
      sheen: "#FEF08A",
      accentInk: "#FFFFFF",
      bg: "#F4F4F0",
      dark: "#0E1014",
      ink: "#121316"
    }
  ],

  BADGE_THEMES: [
    {
      id: "endfield_light",
      name: "终末地 · 荧光黄白",
      bg: "#ECEEEF",
      dark: "#121316",
      accent: "#FFE600"
    },
    {
      id: "endfield_dark",
      name: "终末地 · 暗夜终端",
      bg: "#121418",
      dark: "#090A0C",
      accent: "#FFE600"
    },
    {
      id: "rhodes_navy",
      name: "罗德岛 · 深海蓝白",
      bg: "#EDF3F8",
      dark: "#0F294A",
      accent: "#0098DC"
    },
    {
      id: "wuling_jade",
      name: "武陵科考 · 玄青素灰",
      bg: "#ECF5F4",
      dark: "#103236",
      accent: "#14B8A6"
    },
    {
      id: "industrial_amber",
      name: "基建工程 · 铁灰警示橙",
      bg: "#F2F0ED",
      dark: "#292524",
      accent: "#F97316"
    },
    {
      id: "arctic_slate",
      name: "极简霜白 · 石板冰蓝",
      bg: "#F8FAFC",
      dark: "#334155",
      accent: "#38BDF8"
    }
  ],

  FUNNY_JOBS: [
    {
      company: "宇宙摸鱼研究院",
      jobTitle: "首席带薪摸鱼架构师",
      jobEn: "CHIEF SLACKER ARCHITECT",
      department: "薪水小偷部",
      motto: "只要工位坐得稳，摸鱼也能出绩效"
    },
    {
      company: "修仙熬夜股份有限公司",
      jobTitle: "凌晨三点不睡总监",
      jobEn: "3AM INSOMNIA DIRECTOR",
      department: "黑眼圈生态组",
      motto: "今天一定早睡（第 108 次立Flag）"
    },
    {
      company: "明天再说科技有限公司",
      jobTitle: "DDL 极限冲刺工程师",
      jobEn: "DEADLINE SPRINTER ENG.",
      department: "火烧眉毛救急部",
      motto: "死线之前，皆是灵感酝酿期"
    },
    {
      company: "头发保卫局",
      jobTitle: "防脱发首席研究员",
      jobEn: "FOLLICLE DEFENSE LEAD",
      department: "发际线抢救中心",
      motto: "每一行能跑的代码，都掉过两根头发"
    },
    {
      company: "干饭人联合会",
      jobTitle: "外卖鉴赏十级评委",
      jobEn: "TAKEOUT CRITIC LV.10",
      department: "满减凑单研究所",
      motto: "天大地大，中午吃什么最大"
    },
    {
      company: "起床困难症互助协会",
      jobTitle: "早八全勤幸存者",
      jobEn: "8AM CLASS SURVIVOR",
      department: "闹钟免疫测试组",
      motto: "人已到工位，灵魂还在被窝里"
    },
    {
      company: "暴富祈愿事务所",
      jobTitle: "赛博财神驻场专员",
      jobEn: "CYBER FORTUNE OFFICER",
      department: "中奖玄学研发部",
      motto: "愿世间所有甲方都痛快打款"
    },
    {
      company: "面向报错编程中心",
      jobTitle: "Bug 生态培育大师",
      jobEn: "BUG ECOSYSTEM MASTER",
      department: "能跑别动运维组",
      motto: "本地明明好好的，上线它自己长大了"
    },
    {
      company: "谷圈吃土联盟",
      jobTitle: "痛包战神荣誉专员",
      jobEn: "ITABAG GUARDIAN",
      department: "亚克力鉴赏委员会",
      motto: "买谷一时爽，一直买谷一直爽"
    },
    {
      company: "带薪发呆控股集团",
      jobTitle: "冰美式续命高级专员",
      jobEn: "ICED AMERICANO MEDIC",
      department: "咖啡因依赖中心",
      motto: "血液浓度 80% 均为冰美式"
    },
    {
      company: "甲方意见消化中心",
      jobTitle: "五彩斑斓的黑实现师",
      jobEn: "COLORFUL BLACK DEV",
      department: "第 18 版终稿存档处",
      motto: "还是用第一版吧，好的收到没问题"
    },
    {
      company: "光之学院游戏开发部",
      jobTitle: "勇者等级 LV.99 实习生",
      jobEn: "HERO LV.99 INTERN",
      department: "隐藏彩蛋挖掘组",
      motto: "邦邦咔邦！光正在加载中..."
    }
  ]
};
