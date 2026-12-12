#include "Lang.h"

#include "Config.h"

#include <cstring>

namespace DSE {
namespace Lang {

namespace {

struct Entry {
    const char* key;
    const char* en;
    const char* ru;
    const char* zh;
};

// Single source of truth for every user-facing string. Missing columns fall
// back to English at lookup time; unknown keys render as the key itself.
constexpr Entry kTable[] = {
    // --- Menu intro ---
    { "intro1",
      "Configure how your sustained spells behave.",
      "Настройка поведения ваших продолжительных заклинаний.",
      "配置持续生效法术的行为。" },
    { "intro2",
      "Drain mode removes magicka while the effect is active and refunds it when the effect ends.",
      "Режим слива снимает магию, пока эффект активен, и возвращает её, когда эффект заканчивается.",
      "「消耗」模式在效果持续期间扣除法力，效果结束时返还。" },

    // --- Reset hotkey ---
    { "hotkeyTitle",
      "Reset hotkey - dispel all active spell effects on you",
      "Горячая клавиша сброса - снимает с вас все активные эффекты заклинаний",
      "重置热键 - 驱散你身上所有生效的法术效果" },
    { "hotkeyHint",
      "and despawn summoned creatures. Drained magicka is refunded.",
      "и убирает призванных существ. Слитая магия возвращается.",
      "并遣散召唤生物。已消耗的法力会返还。" },
    { "capturing",
      "Press any key to bind it... (Esc cancels)",
      "Нажмите любую клавишу для назначения... (Esc отменяет)",
      "按下任意按键进行绑定...（Esc 取消）" },
    { "currentKey",
      "Current key: %s",
      "Текущая клавиша: %s",
      "当前按键：%s" },
    { "notSet",
      "Current key: not set",
      "Текущая клавиша: не задана",
      "当前按键：未设置" },
    { "cancel", "Cancel", "Отмена", "取消" },
    { "rebind", "Rebind...", "Назначить заново...", "重新绑定..." },
    { "setHotkey", "Set hotkey...", "Назначить клавишу...", "绑定按键..." },
    { "clear", "Clear", "Сбросить", "清除" },

    // --- Global options ---
    { "language",
      "Interface language",
      "Язык интерфейса",
      "界面语言" },
    { "hideVanilla",
      "Hide vanilla spells",
      "Скрыть ванильные заклинания",
      "隐藏原版法术" },
    { "showAll",
      "Show all spells (before learning)",
      "Показать все заклинания (до изучения)",
      "显示所有法术（包括未学习）" },
    { "showAllHint",
      "List every sustained spell from all loaded mods, even unlearned ones; settings apply once learned.",
      "Показывать все продолжительные заклинания из всех загруженных модов, даже невыученные; настройки применятся после изучения.",
      "列出所有已加载模组中的全部持续法术（包括未学习的）；学会后设置即生效。" },
    { "learnSpells",
      "Learn spells from the menu",
      "Изучать заклинания из меню",
      "从菜单学习法术" },
    { "learnSpellsHint",
      "Adds a \"Learn\" button to spells you have not learned yet (visible with \"Show all spells\"), so you can add them to your spellbook straight from here — handy for testing mod spells. Learning goes through the game's own mechanic.",
      "У ещё не изученных заклинаний (видны при «Показать все заклинания») появится кнопка «Изучить» — можно добавить заклинание в книгу прямо отсюда, удобно для тестов модовых заклинаний. Изучение идёт через игровую механику.",
      "为尚未学习的法术（在「显示所有法术」下可见）会显示「学习」按钮——可以直接从这里加入法术书，方便测试模组法术。学习通过游戏自身机制完成。" },
    { "learnSpell", "Learn", "Изучить", "学习" },
    { "reserveMana",
      "Reserve magicka while maintained",
      "Занятая мана (поддержание)",
      "维持期间占用法力" },
    { "reserveManaHint",
      "The spell costs exactly the configured amount — the game charges it on every cast, so recasts work whenever you have that much magicka. While the effect is active the amount stays reserved: regeneration stops at the cap, so the top of the bar stays empty by that amount; the cap is released when the effect ends and the bar refills.",
      "Заклинание стоит ровно настроенную сумму — игра списывает её при каждом касте, поэтому повторный каст возможен, если магии хватает. Пока эффект активен, эта сумма занята: восстановление останавливается на границе резерва — верхняя часть столбика остаётся пустой; после окончания эффекта граница снимается и столбик заполняется.",
      "法术只消耗设定的数值——每次施法时由游戏直接扣除，只要法力足够就能再次施法。效果持续期间该数额被占用：法力恢复在占用上限处停止——法力槽顶部保持空余；效果结束后上限解除，法力槽重新填满。" },
    { "applyCostReductions",
      "Apply cost reductions (vanilla price)",
      "Учитывать снижения стоимости (ванильная цена)",
      "应用成本减免（原版价格）" },
    { "applyCostReductionsHint",
      "Off (default): a managed spell costs exactly the configured amount. On: the game's own cost calculation stands, so your cost reductions (perks, gear, effects) are applied on top — the displayed and charged price may then differ from the configured amount.",
      "Выкл. (по умолчанию): управляемое заклинание стоит ровно настроенную сумму. Вкл.: действует игровой расчёт цены — сверху применяются ваши снижения стоимости (перки, снаряжение, эффекты), поэтому отображаемая и списываемая цена может отличаться от настроенной.",
      "关闭（默认）：受管理的法术只消耗设定的数值。开启：采用游戏自身的成本计算——你的成本减免（天赋、装备、效果）会叠加其上，因此显示或扣除的价格可能与设定值不同。" },
    { "verboseLogging",
      "Verbose debug logging",
      "Подробное логирование отладки",
      "详细调试日志" },
    { "verboseLoggingHint",
      "Writes per-cast bookkeeping (cost overrides, reserve, magicka changes) to a rotating log file for troubleshooting. Leave off unless you are debugging. The file path is shown under the checkbox.",
      "Записывает служебную информацию по каждому касту (переопределения стоимости, резерв, изменения магии) в ротационный лог-файл для диагностики. Выключайте, если не отлаживаете. Путь к файлу показан под чекбоксом.",
      "将每次施法的详细记录（费用覆盖、法力储备、法力变化）写入轮换日志文件，便于排查问题。除非需要调试，否则请保持关闭。文件路径显示在复选框下方。" },
    { "refreshList",
      "Refresh spell list",
      "Обновить список заклинаний",
      "刷新法术列表" },
    { "noSpells",
      "No sustained spells to configure.",
      "Нет продолжительных заклинаний для настройки.",
      "没有可配置的持续法术。" },

    // --- Per-spell settings ---
    { "enabled", "Enabled", "Включено", "启用" },
    { "standardCost", "Standard cost", "Обычная стоимость", "正常消耗" },
    { "drainOnCast", "Fixed cost", "Фиксированная стоимость", "固定消耗" },
    { "drainAmount", "Cast cost", "Стоимость каста", "施法消耗" },
    { "magickaPerCast", "magicka per cast", "магии за каст", "点法力" },
    { "overrideDuration", "Override duration", "Переопределить длительность", "覆盖持续时间" },
    { "duration", "Duration", "Длительность", "持续时间" },
    { "seconds", "seconds", "секунд", "秒" },
    { "formID", "FormID: %s", "FormID: %s", "FormID：%s" },
    { "modSource", "Source mod: %s", "Мод-источник: %s", "来源模组：%s" },
    { "unlearnedTag", "not learned", "не изучено", "未学习" },
    { "notLearnedHint",
      "You have not learned this spell yet; settings apply once you do.",
      "Вы ещё не изучили это заклинание; настройки применятся после изучения.",
      "你尚未学习该法术；学会后设置生效。" },

    // --- School names ---
    { "schoolAlteration", "Alteration", "Преображение", "变化系" },
    { "schoolConjuration", "Conjuration", "Призыв", "召唤系" },
    { "schoolDestruction", "Destruction", "Разрушение", "毁灭系" },
    { "schoolIllusion", "Illusion", "Иллюзия", "幻术系" },
    { "schoolRestoration", "Restoration", "Восстановление", "恢复系" },
    { "schoolMisc", "Miscellaneous", "Разное", "杂项" },

    // --- Subcategory names ---
    { "subHealing", "Healing", "Исцеление", "治疗" },
    { "subCuring", "Curing", "Излечение", "治愈" },
    { "subTurnUndead", "Turn undead", "Изгнание нежити", "驱散亡灵" },
    { "subWards", "Wards", "Обереги", "防护结界" },
    { "subDamage", "Damage", "Урон", "伤害" },
    { "subSummoning", "Summoning", "Призыв", "召唤" },
    { "subReanimation", "Reanimation", "Воскрешение", "复活" },
    { "subBoundWeapons", "Bound weapons", "Призывное оружие", "召唤武器" },
    { "subBanish", "Banishment", "Изгнание", "放逐" },
    { "subCalm", "Calm", "Успокоение", "平静" },
    { "subFrenzy", "Frenzy", "Ярость", "狂乱" },
    { "subDemoralize", "Demoralize", "Деморализация", "动摇" },
    { "subInvisibility", "Invisibility", "Невидимость", "隐形" },
    { "subRally", "Rally", "Подбадривание", "激励" },
    { "subTelekinesis", "Telekinesis", "Телекинез", "心灵传动" },
    { "subUtility", "Utility", "Полезные", "实用法术" },
    { "subOther", "Other", "Прочее", "其他" },
};

}  // namespace

Language Get()
{
    const int value = Config::GetSingleton()->GetLanguage();
    if (value < 0 || value > 2) {
        return Language::kEnglish;
    }
    return static_cast<Language>(value);
}

const char* NativeName(Language a_lang)
{
    switch (a_lang) {
    case Language::kRussian:
        return "Русский";
    case Language::kChinese:
        return "简体中文";
    default:
        return "English";
    }
}

std::string T(const char* a_key)
{
    for (const auto& entry : kTable) {
        if (std::strcmp(entry.key, a_key) == 0) {
            const char* value = entry.en;
            switch (Get()) {
            case Language::kRussian:
                value = entry.ru;
                break;
            case Language::kChinese:
                value = entry.zh;
                break;
            default:
                break;
            }
            if (!value || *value == '\0') {
                value = entry.en;
            }
            return value;
        }
    }
    return a_key;
}

std::string TF(const char* a_key, const char* a_arg)
{
    const std::string format = T(a_key);
    const auto pos = format.find("%s");
    if (pos == std::string::npos) {
        return format;
    }
    return format.substr(0, pos) + a_arg + format.substr(pos + 2);
}

}  // namespace Lang
}  // namespace DSE