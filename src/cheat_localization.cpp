#include "rf/cheat_localization.hpp"
#include <array>
#include <iterator>

namespace rf {
namespace {
constexpr std::array<const char*,BS_CHEAT_REASON_COUNT> Codes{
    "ATTRIBUTE_RANGE","LEVEL_MISMATCH","EMPTY_NAME","UNSAFE_NAME",
    "INVALID_ONLINE_ID","ILLEGAL_ROLE","ROLE_CHANGE","DRAGON_ARMOUR",
    "WEAPON_UPGRADE","FORBIDDEN_EVENT","EVENT_HOST_ONLY","EVENT_PERMISSION",
    "DUPLICATE_DEATH","EVENT_NETWORK_ID","PLAYER_DAMAGE_CHANNEL",
    "PROTECTED_NPC","FORBIDDEN_BULLET","UNKNOWN","SPELL_WEAPON","BOW_WEAPON","SKILL_WEAPON"
};
using Labels=std::array<const wchar_t*,BS_CHEAT_REASON_COUNT>;
constexpr Labels LabelsByLanguage[]{
    {L"Attribute exceeds allowed limit",L"Level does not match attributes",L"Empty character name",L"Unsafe characters in name",
     L"Invalid online player ID",L"Invalid player type",L"Unauthorized player type change",L"Dragon form/armor mismatch",
     L"Weapon upgrade exceeds reported limit",L"Forbidden event",L"Host-only event from non-host",L"Event permission violation",
     L"Repeated death event",L"Event player ID mismatch",L"Player targeted via NPC damage message",L"Protected NPC permission violation",
     L"Forbidden projectile",L"Reason unavailable"},
    {L"属性超过允许上限",L"等级与属性合计不符",L"角色名为空",L"角色名含禁止字符",
     L"联机玩家编号异常",L"角色类型非法",L"未经允许切换角色类型",L"龙形态与护甲冲突",
     L"武器强化超过申报上限",L"发送禁止事件",L"非火主发送火主专用事件",L"事件操作无权限",
     L"重复发送死亡事件",L"事件中的玩家编号不符",L"用NPC伤害消息指定玩家",L"无权限影响受保护NPC",
     L"发送禁止弹丸",L"原因未记录"},
    {L"屬性超過允許上限",L"等級與屬性合計不符",L"角色名稱為空",L"角色名稱含禁止字元",
     L"連線玩家編號異常",L"角色類型非法",L"未經允許切換角色類型",L"龍形態與防具衝突",
     L"武器強化超過申報上限",L"傳送禁止事件",L"非房主傳送房主專用事件",L"事件操作無權限",
     L"重複傳送死亡事件",L"事件中的玩家編號不符",L"以NPC傷害訊息指定玩家",L"無權限影響受保護NPC",
     L"傳送禁止彈丸",L"原因未記錄"},
    {L"能力値の上限超過",L"レベルと能力値が不一致",L"キャラクター名が空",L"名前に禁止文字",
     L"オンラインIDが無効",L"不正なプレイヤー種別",L"許可されない種別変更",L"竜体と防具が不一致",
     L"武器強化値が申告上限超過",L"禁止イベント",L"非ホストからホスト専用イベント",L"イベント権限違反",
     L"死亡イベントの重複",L"イベントのプレイヤーID不一致",L"NPCダメージ通知でプレイヤー指定",L"保護NPCへの権限違反",
     L"禁止された弾",L"理由を取得できません"},
    {L"능력치 허용 상한 초과",L"레벨과 능력치 합계 불일치",L"캐릭터 이름이 비어 있음",L"이름에 금지 문자 포함",
     L"온라인 플레이어 ID 오류",L"잘못된 플레이어 유형",L"허용되지 않은 유형 변경",L"용의 형상과 방어구 불일치",
     L"무기 강화가 신고된 상한 초과",L"금지된 이벤트",L"호스트 전용 이벤트를 비호스트가 전송",L"이벤트 권한 위반",
     L"사망 이벤트 반복",L"이벤트의 플레이어 ID 불일치",L"NPC 피해 메시지로 플레이어 지정",L"보호된 NPC에 대한 권한 위반",
     L"금지된 투사체",L"사유를 확인할 수 없음"},
    {L"Attribut au-delà de la limite",L"Niveau incohérent avec les attributs",L"Nom du personnage vide",L"Caractères interdits dans le nom",
     L"Identifiant de joueur en ligne invalide",L"Type de joueur invalide",L"Changement de type non autorisé",L"Forme draconique et armure incompatibles",
     L"Amélioration d'arme au-delà du maximum déclaré",L"Événement interdit",L"Événement réservé à l'hôte envoyé par un invité",L"Violation des droits d'événement",
     L"Événement de mort répété",L"Identifiant du joueur incohérent dans l'événement",L"Joueur visé par un message de dégâts PNJ",L"Droits insuffisants sur un PNJ protégé",
     L"Projectile interdit",L"Motif indisponible"},
    {L"Attribut über dem erlaubten Grenzwert",L"Stufe passt nicht zu den Attributen",L"Leerer Charaktername",L"Verbotene Zeichen im Namen",
     L"Ungültige Online-Spieler-ID",L"Ungültiger Spielertyp",L"Nicht erlaubter Spielertypwechsel",L"Drachenform und Rüstung unvereinbar",
     L"Waffenverstärkung über gemeldetem Maximum",L"Verbotenes Ereignis",L"Host-Ereignis von einem Nicht-Host",L"Fehlende Ereignisberechtigung",
     L"Wiederholtes Todesereignis",L"Spieler-ID im Ereignis stimmt nicht überein",L"Spielerziel in einer NPC-Schadensnachricht",L"Keine Berechtigung für geschützten NPC",
     L"Verbotenes Projektil",L"Grund nicht verfügbar"},
    {L"Attributo oltre il limite consentito",L"Livello incoerente con gli attributi",L"Nome del personaggio vuoto",L"Caratteri vietati nel nome",
     L"ID giocatore online non valido",L"Tipo di giocatore non valido",L"Cambio di tipo non autorizzato",L"Forma draconica e armatura incompatibili",
     L"Potenziamento arma oltre il massimo dichiarato",L"Evento vietato",L"Evento riservato all'host inviato da altri",L"Permessi evento insufficienti",
     L"Evento di morte ripetuto",L"ID giocatore nell'evento non corrispondente",L"Giocatore bersaglio di un messaggio danni NPC",L"Permessi insufficienti su NPC protetto",
     L"Proiettile vietato",L"Motivo non disponibile"},
    {L"Atributo por encima del límite",L"Nivel incoherente con los atributos",L"Nombre de personaje vacío",L"Caracteres prohibidos en el nombre",
     L"ID de jugador en línea no válido",L"Tipo de jugador no válido",L"Cambio de tipo no autorizado",L"Forma de dragón y armadura incompatibles",
     L"Mejora de arma superior al máximo declarado",L"Evento prohibido",L"Evento exclusivo del anfitrión enviado por otro",L"Permiso de evento insuficiente",
     L"Evento de muerte repetido",L"ID de jugador del evento incorrecto",L"Jugador señalado por un mensaje de daño a PNJ",L"Sin permiso sobre un PNJ protegido",
     L"Proyectil prohibido",L"Motivo no disponible"},
    {L"Atributo por encima del límite",L"Nivel incoherente con los atributos",L"Nombre de personaje vacío",L"Caracteres prohibidos en el nombre",
     L"ID de jugador en línea inválido",L"Tipo de jugador inválido",L"Cambio de tipo no autorizado",L"Forma de dragón y armadura incompatibles",
     L"Mejora del arma supera el máximo declarado",L"Evento prohibido",L"Evento exclusivo del anfitrión enviado por otro",L"Permiso de evento insuficiente",
     L"Evento de muerte repetido",L"ID del jugador en el evento incorrecto",L"Jugador señalado por un mensaje de daño a PNJ",L"Sin permiso sobre un PNJ protegido",
     L"Proyectil prohibido",L"Motivo no disponible"},
    {L"Atrybut przekracza dozwolony limit",L"Poziom niezgodny z atrybutami",L"Pusta nazwa postaci",L"Niedozwolone znaki w nazwie",
     L"Nieprawidłowy identyfikator gracza online",L"Nieprawidłowy typ gracza",L"Niedozwolona zmiana typu gracza",L"Smocza postać niezgodna ze zbroją",
     L"Ulepszenie broni ponad zgłoszone maksimum",L"Zabronione zdarzenie",L"Zdarzenie gospodarza wysłane przez innego gracza",L"Brak uprawnień do zdarzenia",
     L"Powtórzone zdarzenie śmierci",L"Niezgodny identyfikator gracza w zdarzeniu",L"Gracz celem komunikatu obrażeń NPC",L"Brak uprawnień wobec chronionego NPC",
     L"Zabroniony pocisk",L"Powód niedostępny"},
    {L"Atributo acima do limite permitido",L"Nível incompatível com os atributos",L"Nome do personagem vazio",L"Caracteres proibidos no nome",
     L"ID de jogador online inválido",L"Tipo de jogador inválido",L"Mudança de tipo não autorizada",L"Forma de dragão incompatível com armadura",
     L"Melhoria da arma acima do máximo informado",L"Evento proibido",L"Evento exclusivo do anfitrião enviado por outro",L"Permissão de evento insuficiente",
     L"Evento de morte repetido",L"ID do jogador no evento não corresponde",L"Jogador como alvo em mensagem de dano de NPC",L"Sem permissão sobre NPC protegido",
     L"Projétil proibido",L"Motivo indisponível"},
    {L"Atributo acima do limite permitido",L"Nível incompatível com os atributos",L"Nome da personagem vazio",L"Caracteres proibidos no nome",
     L"ID de jogador online inválido",L"Tipo de jogador inválido",L"Alteração de tipo não autorizada",L"Forma de dragão incompatível com armadura",
     L"Melhoria da arma acima do máximo declarado",L"Evento proibido",L"Evento exclusivo do anfitrião enviado por outro",L"Permissão de evento insuficiente",
     L"Evento de morte repetido",L"ID do jogador no evento não corresponde",L"Jogador como alvo em mensagem de dano de NPC",L"Sem permissão sobre NPC protegido",
     L"Projétil proibido",L"Motivo indisponível"},
    {L"Характеристика превышает допустимый предел",L"Уровень не соответствует характеристикам",L"Пустое имя персонажа",L"Запрещённые символы в имени",
     L"Недопустимый сетевой ID игрока",L"Недопустимый тип игрока",L"Недопустимая смена типа игрока",L"Форма дракона несовместима с бронёй",
     L"Усиление оружия выше заявленного максимума",L"Запрещённое событие",L"Событие хоста отправлено другим игроком",L"Нет прав на событие",
     L"Повторное событие смерти",L"ID игрока в событии не совпадает",L"Игрок указан в сообщении об уроне NPC",L"Нет прав на защищённого NPC",
     L"Запрещённый снаряд",L"Причина недоступна"}
};
constexpr const wchar_t* OverflowLabels[]{
    L"More reasons: see log",L"更多原因见日志",L"更多原因請見日誌",L"他の理由はログを参照",L"추가 사유는 로그 참조",
    L"Autres motifs : voir le journal",L"Weitere Gründe: siehe Protokoll",L"Altri motivi: consulta il registro",
    L"Más motivos: consulta el registro",L"Más motivos: consulta el registro",L"Więcej powodów w dzienniku",
    L"Mais motivos: consulte o registro",L"Mais motivos: consulte o registo",L"Остальные причины см. в журнале"
};
static_assert(std::size(LabelsByLanguage)==GameLanguageCount);
static_assert(std::size(OverflowLabels)==GameLanguageCount);
std::size_t LanguageIndex(GameLanguage language) noexcept {
    const auto value=static_cast<std::size_t>(language);
    return value<GameLanguageCount?value:0;
}
}
const char* CheatReasonCode(u32 reason) noexcept {
    return Codes[reason<Codes.size()?reason:BS_CHEAT_UNKNOWN];
}
const wchar_t* CheatReasonLabel(u32 reason,GameLanguage language) noexcept {
    if(reason>=BS_CHEAT_SPELL_WEAPON && reason<=BS_CHEAT_SKILL_WEAPON) {
        constexpr const wchar_t* en[]={L"Spell incompatible with hit weapon",L"Bow skill incompatible with hit weapon",L"Skill behavior incompatible with hit weapon"};
        constexpr const wchar_t* zh[]={L"法术与命中武器不符",L"弓弩战技与命中武器不符",L"战技行为与命中武器不符"};
        return (language==GameLanguage::SimplifiedChinese || language==GameLanguage::TraditionalChinese?zh:en)[reason-BS_CHEAT_SPELL_WEAPON];
    }
    return LabelsByLanguage[LanguageIndex(language)][reason<BS_CHEAT_REASON_COUNT?reason:BS_CHEAT_UNKNOWN];
}
const wchar_t* CheatReasonOverflowLabel(GameLanguage language) noexcept {
    return OverflowLabels[LanguageIndex(language)];
}

std::wstring FormatCheatReasons(u64 reasons,GameLanguage language) {
    constexpr u64 Supported=(u64{1}<<BS_CHEAT_REASON_COUNT)-1;
    const bool unsupported=(reasons&~Supported)!=0;
    reasons&=Supported;
    
    if(!reasons || unsupported)reasons|=u64{1}<<BS_CHEAT_UNKNOWN;
    std::wstring result;
    result.reserve(512);
    for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason)if(reasons&(u64{1}<<reason)){
        if(!result.empty())result+=L"; ";
        result+=CheatReasonLabel(reason,language);
    }
    return result;
}
}
