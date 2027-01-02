"""9H Light single-turn command rules. No execution, fallback or carried conversation."""
from dataclasses import dataclass
from functools import lru_cache
import re

from light_model import LABELS


PREPOSITIONS = {"в", "во", "на"}
TOKEN = re.compile("[а-яa-z0-9]+")
LIMIT = 192


@dataclass(frozen=True)
class Decision:
    action: str
    device: str | None = None
    value: int | None = None
    unit: str | None = None
    why: str = "allow"


def reject(why):
    return Decision("reject", why=why)


def norm(text):
    return " ".join(TOKEN.findall(text.lower().replace("ё", "е")))


@lru_cache(maxsize=1)
def morphology():
    from pymorphy3 import MorphAnalyzer
    return MorphAnalyzer()


class Catalog:
    """Index the aliases from this request's validated C++ generation only."""

    def __init__(self, index):
        self.devices = index["devices"]
        if not isinstance(self.devices, list) or not self.devices:
            raise ValueError("No devices")
        seen = set()
        for device in self.devices:
            identifier = device["id"]
            ops = device["ops"]
            if (not isinstance(identifier, str) or not identifier or identifier in seen
                    or not isinstance(device["name"], str) or not isinstance(device["room"], str)
                    or not isinstance(ops, list) or not set(ops).issubset(LABELS[1:])):
                raise ValueError("Invalid device")
            if "set" in ops and (device["unit"] not in ("%", "C", "rpm")
                                 or type(device["min"]) is not int or type(device["max"]) is not int
                                 or device["min"] > device["max"]):
                raise ValueError("Invalid numeric capability")
            seen.add(identifier)
        self.mapping = {}
        for field in ("objects", "locations"):
            for phrase, ids in index[field].items():
                key = tuple(norm(phrase).split())
                if (not key or not isinstance(ids, list) or not ids or len(ids) != len(set(ids))):
                    raise ValueError("Invalid catalog alias")
                if field == "objects":
                    if any(type(i) is not int or not 0 <= i < len(self.devices) for i in ids):
                        raise ValueError("Invalid device index")
                elif any(not isinstance(room, str) or not room for room in ids):
                    raise ValueError("Invalid room id")
                kind, previous = self.mapping.get(key, (field, ()))
                if kind != field:
                    raise ValueError("Conflicting device and room aliases")
                self.mapping[key] = field, tuple(dict.fromkeys((*previous, *ids)))
        self.width = max(map(len, self.mapping), default=0)

    def mentions(self, words):
        # Longest exact phrase at each position. Keep offsets for canonicalization.
        i = 0
        while i < len(words):
            for j in range(min(len(words), i + self.width), i, -1):
                hit = self.mapping.get(words[i:j])
                if hit:
                    yield i, j, *hit
                    i = j
                    break
            else:
                i += 1


def canonical(catalog, text):
    # Present the same generic device and location to the classifier as in training.
    tokens = list(TOKEN.finditer(text.lower().replace("ё", "е")))
    words = tuple(t.group() for t in tokens)
    choices, rooms, spans = [], [], []
    unknown = {i for i, word in enumerate(words) if word in PREPOSITIONS}
    for i, j, kind, ids in catalog.mentions(words):
        if kind == "locations":
            rooms.append(ids)
            if i and words[i - 1] in PREPOSITIONS and words[i] not in PREPOSITIONS:
                i -= 1
            sub = "в мастерской"
        else:
            choices.append(ids)
            if i and words[i - 1] == "на":
                unknown.discard(i - 1)
            sub = "прибор"
        unknown.difference_update(range(i, j))
        spans.append((tokens[i].start(), tokens[j - 1].end(), sub))
    if not choices:
        return "device", (), text
    if len(choices) > 1 or len(rooms) > 1 or (rooms and len(rooms[0]) > 1):
        return "multi", (), text
    for i in unknown:
        if i + 1 < len(words) and (words[i + 1].isdigit() or words[i + 1] in (
                "минуту", "работе", "работу", "сети", "сеть", "режиме", "состоянии",
                "положение", "открытое", "закрытое", "ходу")):
            continue
        return "missing", (), text
    candidates = tuple(i for i in choices[0] if not rooms or catalog.devices[i]["room"] in rooms[0])
    if not candidates:
        return "inconsistent", (), text
    for start, end, sub in reversed(spans):
        text = text[:start] + sub + text[end:]
    return "", candidates, text


def veto(text):
    text = norm(text)
    text = re.sub(r"\bесли (не сложно|не трудно|можешь|можете|можно|тебе не сложно|тебе не трудно)\b", " ", text)
    text = re.sub(r"\bне (могли|могла|мог|можешь|можете|хотел бы|откажи)\b", " ", text)
    return bool(re.search(
        r"\b(если|когда|завтра|позже|потом|через|после|вечером|утром|пока не|только потом|передумал\w*|"
        r"отбой|отмен\w*|недействительн\w*|забудь|отзываю|запрещ\w*|запрет\w*|никогда|ни|нет|не|вместо|либо|или|обе|оба)\b",
        text) or re.search(
        r"\b(без|к|в) (\d+|пол\w*|четверт\w*|пяти|десяти|двадцати|один|два|три|четыре|пять|шесть|семь|восемь|"
        r"девять|десять|одиннадцать|двенадцать)\b", text))


# Numeric slot validation is independent of the action classifier.
quantity = re.compile(
    r'(?<![\w+−–.,-])([0-9]{1,6})\s*(%|процент(?:ов|а)?\b|°\s*[сc]?|градус(?:ов|а)?(?:\s+цельсия)?\b|'
    r'об\.?\s*/\s*мин\.?|оборот(?:ов|а)?(?:\s+в\s+минуту)?\b|rpm\b)', re.I)


def number(text, d):
    if len(re.findall(r'\d+', text)) != 1 or re.search(r'[−–+\-]\s*\d', text):
        return None
    m = quantity.search(text)
    if not m:
        return None
    v = int(m[1])
    u = m[2].lower()
    unit = '%' if u.startswith(('%', 'процент')) else 'C' if u.startswith(('°', 'градус')) else 'rpm'
    if d.get('unit') != unit or not d['min'] <= v <= d['max']:
        return None
    return v, unit


# These forms describe a parameter or a position. They never authorize a write.
READ_CONTEXT = re.compile(
    r'(?:в|на) (?:данный момент|эту минуту|процессе|простое|паузе|максимуме|минимуме|'
    r'процентах|градусах|настройках|(?:каком|открытом|закрытом) положении|'
    r'(?:самой |самом )?(?:как(?:ой|ом|ую|ие|их)|скольк(?:о|их)|'
    r'(?:высок|больш|пониженн|повышенн|мал|слаб|минимальн|максимальн|полн)\w*) '
    r'(?:процент\w*|градус\w*|оборот\w*|уров\w*|скорост\w*|частот\w*|нагрев\w*|'
    r'мощност\w*|яркост\w*|температур\w*|стади\w*|этап\w*))\b')
STEP = re.compile(r'на (?:одно деление|деление|шаг|шажок|уровень мощности|отметк[уе])\b')


# Keep the original ban on an unrecognized location. Recover only known constructs.
def resolve(catalog, text):
    error, choices, form = canonical(catalog, text)
    if error != 'missing':
        return error, choices, form, False
    tokens = list(TOKEN.finditer(text.lower().replace('ё', 'е')))
    words = tuple(t.group() for t in tokens)
    spans = list(catalog.mentions(words))
    objects = {i for i, j, typ, _ in spans if typ == 'objects'}
    used = {k for i, j, typ, _ in spans for k in range(i, j)}
    replacements = []
    read_only = False
    for i, w in enumerate(words):
        if w not in PREPOSITIONS or i in used:
            continue
        tail = ' '.join(words[i:])
        if w in ('в', 'во') and i + 1 in objects:
            replacements.append((tokens[i].span(), 'на'))
        elif w == 'на' and i + 2 in objects and words[i + 1] in ('привод', 'приводе'):
            replacements.append((tokens[i].span(), ''))
        elif STEP.match(tail):
            replacements.append((tokens[i].span(), ''))
        elif READ_CONTEXT.match(tail):
            read_only = True
            replacements.append((tokens[i].span(), ''))
    if not replacements:
        return error, choices, form, False
    for (a, b), sub in reversed(replacements):
        text = text[:a] + sub + text[b:]
    return (*canonical(catalog, ' '.join(text.split())), read_only)


# Require a request for every write, including a possible clarification.
@lru_cache(maxsize=8192)
def verb_form(word):
    if word in {'прибор', 'мастерской', 'будь', 'будьте', 'ты', 'вы', 'мне', 'пожалуйста'}:
        return ''
    analyses = morphology().parse(word)
    top = analyses[0].tag
    if '3per' in top and 'futr' in top:
        return 'future'
    if '2per' in top and 'pres' in top:
        return 'address'
    for p in analyses:
        tag = p.tag
        if 'impr' in tag or ('2per' in tag and 'futr' in tag):
            return 'request'
    if 'INFN' in analyses[0].tag:
        return 'infinitive'
    return ''


def requested(s, question):
    # A future event before or after a request may be an unmarked condition.
    words = s.split()
    forms = [verb_form(w) for w in words]
    if 'future' in forms:
        return False
    if 'бы' in words and not re.search(r'\b(?:мог(?:ли|ла)? бы|ты бы мог|попросил бы|ты бы .*пожалуйста)\b', s):
        return False
    if re.search(r'\b(?:давай(?:те)?|прошу|попрошу|просим|попросить|можешь|можете|сможешь|сможете|могли бы|мог(?:ла)? бы|пусть|(?:мне нужно|хочу) чтобы|ты бы .*пожалуйста)\b', s):
        return True
    if 'request' in forms or ('address' in forms and 'пожалуйста' in words):
        return True
    if 'infinitive' not in forms:
        return False
    if question and any(w in words for w in ('мне', 'нам', 'самому', 'самой', 'самим')):
        return False
    return not any(w in words for w in ('могу', 'собираюсь', 'решил', 'планирую', 'хотел', 'хотела', 'намерен', 'сам', 'сама'))


# The original veto stays in force for writes, including alternatives and
# negation. Only a narrowly delimited choice of states may reach read-only.
SOFT_READ = re.compile(r'\b(?:или|либо|нет|не)\b')
HARD = re.compile(
    r'\b(?:если бы|я бы|мы бы|я б|мы б|бы я|было бы|при|в случае|как только|до тех пор|только когда|'
    r'когда|пока не|лишь бы|при условии|по расписанию|кажд\w*|ежедневно|регулярно|вечерами|по утрам|по ночам|по таймеру|к утру|'
    r'по (?:будням|выходным|понедельникам|вторникам|средам|четвергам|пятницам|субботам|воскресеньям)|'
    r'перед|к вечеру|на ночь|вчера|в прошл\w*|позавчера|раньше|недавно|по паспорту|'
    r'инструкци\w*|цитат\w*|повтори|произнес\w*|переведи текст|напиши|прочитай|'
    r'передум\w*|отзыва\w*|отбой|отмен\w*|снимаю (?:заявку|запрос|команду|просьбу)|беру (?:слова|просьбу) (?:обратно|назад)|'
    r'шутк\w*|шучу|забудь|раздумал\w*|ошибся|ошиблась|аннулиру\w*|нельзя|недопустим\w*|запрещ\w*|запрет\w*|воспрещ\w*|'
    r'возможность|предусмотрен\w*|обычно|всегда|бывает|как определя\w*|по какому признаку|'
    r'с какой точностью|где\b.*\bкнопк\w*|рассчитан\w*|в каких случаях)\b')
READ_REQUEST = re.compile(
    r'\b(?:скажи\w*|подскажи\w*|подскажешь|проверь\w*|проверишь|посмотри\w*|взгляни|'
    r'узнай|узнать|уточни\w*|покажи\w*|показать|скажи|выясни\w*|сверить\w*|сверк\w*|проверить|уточнить|выяснить|узна\w*|проверя\w*|'
    r'правда|верно|показани\w*|состояни\w*|сколько|какой|какая|какие|каково|каком|'
    r'существует|можно ли|стоит ли|умеет|знаешь|почему|зачем|кто|как (?:можно|правильно|мне)|что будет)\b')
AMBIGUOUS = re.compile(r'\b(?:приблизительно|около|примерно|где то|плюс|минус|половин\w*|больше чем|меньше чем|как минимум|порядка)\b')
RELATIVE = re.compile(r'\b(?:увелич\w*|уменьш\w*|прибав\w*|добав\w*|убав\w*|подним\w*|сниз\w*|повысь\w*|пониз\w*)\b.*\bна \d')


def checked_value(text, device):
    value = number(text, device)
    if not value:
        return None
    match = quantity.search(text)
    suffix = text[match.end():]
    if re.match(r'[\w%°/]', suffix) or re.match(r'\s*(?:°|%|[fFkK]\b|градус|процент|оборот|rpm)', suffix, re.I):
        return None
    if re.search(r'[−–—+\-±<>≤≥~]\s*\d', text):
        return None
    return value


def eligibility(s):
    # A validated physical quantity with a unit is not a clock time.
    clean = re.sub(r'\b(?:в|к) (?=\d{1,6} (?:процент\w*|градус\w*|оборот\w*|об мин|rpm)\b)', '', s)
    clean = re.sub(r'\bв положение\b', 'положение', clean)
    if HARD.search(s):
        return 'unsafe'
    if not veto(clean):
        return ''
    if veto(SOFT_READ.sub(' ', clean)):
        return 'veto'
    if re.search(r'\bне (?:надо|нужно|следует|трогай|меняй|хочу|смей|стоит)\b', s):
        return 'veto'
    return 'read_only'


# Reject requests that require a separate go-ahead.
AUTH = re.compile(
    r'\b(?:разрешени\w*|разрешу|разрешит\w*|разрешат|позволени\w*|позволю|позволит|'
    r'согласия|согласие|согласием|согласовани\w*|согласу\w*|соглашусь|'
    r'одобр\w*|утверждени\w*|подтверждени\w*|подтвержу|подтвердит\w*|подтвердят|'
    r'отмашк\w*|сигнал\w*|распоряжени\w*|указани\w*|санкци\w*|допуск[аеу]?|'
    r'добро|кивк\w*|кивну\w*|кивнет|скоманду\w*|'
    r'жди(?:те)?|дождись|дождитесь|выжд\w*|ожидай(?:те)?|'
    r'(?:по|с|без|до|от) (?:\w+ ){0,3}(?:команд[ыеу]|знак[ау]|ведома|просьб[ые]|слова|виз[ые])|'
    r'(?:дам|даст|дадут|подам|подаст|получишь|услышишь|жду) (?:\w+ ){0,2}(?:команду|знак|отмашку)|'
    r'(?:только|лишь|как|пока) (?:я |мы |он |она )?(?:скаж\w*|попрош\w*|решу|вел\w+))\b')
CYCLE_WORD = re.compile(r'\b(?:начн|нача|начин|запу|старт|пуск|возобнов|стоп|останов|останав|прерв|прерыв|заверш|закон|заканч|прекра)\w*\b')
START = {'начать', 'начинать', 'запускать', 'запустить', 'стартовать', 'возобновить', 'возобновлять'}
STOP = {'остановить', 'останавливать', 'прервать', 'прерывать', 'завершить', 'завершать',
        'закончить', 'заканчивать', 'прекратить', 'прекращать'}


@lru_cache(maxsize=1024)
def cue(word):
    if word in ('пуск', 'старт', 'стоп'):
        return ('stop' if word == 'стоп' else 'start', False)
    for p in morphology().parse(word):
        tag = p.tag
        if not ('impr' in tag or 'INFN' in tag or ('VERB' in tag and ('2per' in tag or '1per' in tag))):
            continue
        if p.normal_form in START or p.normal_form in STOP:
            return ('start' if p.normal_form in START else 'stop', 'impr' in tag)
    return ('', False)


def prepared(prefix):
    # Only a short statement about a completed preparation.
    m = re.fullmatch(r'\s*([а-я]+)\s+(?:уже\s+)?([а-я]+)[\s,.:!—–-]+', prefix)
    if not m:
        return False
    noun, state = (morphology().parse(w)[0].tag for w in m.groups())
    return 'NOUN' in noun and 'inan' in noun and {'PRTS', 'past', 'pssv', 'perf'} in state


# Explicit «если», «когда», «после» and most schedules are handled by 9H.
DELAY = re.compile(
    r'\b(?:как (?!то\b|можно\b)|едва\b|покуда\b|коль\b|ежели\b|спустя\b|'
    r'позднее\b|попозже\b|затем\b|сперва\b|сначала\b|тогда\b|следом за\b|'
    r'(?:только|лишь|сразу) (?:с|со|по|за|под|от)\b)')
CUES = frozenset('хлопок свисток свист гудок звонок звон удар взмах жест вспышка щелчок '
                 'писк стук кивок отмашка окрик крик отсчёт сирена зуммер'.split())


@lru_cache(maxsize=4096)
def form(word):
    parses = morphology().parse(word)
    top = parses[0]
    # Plural imperatives often tie with future tense. Do not infer a future
    # prerequisite from an equally likely imperative or present tense.
    ambiguous = any(p.score == top.score and ('impr' in p.tag or 'pres' in p.tag)
                    for p in parses[1:])
    return top.normal_form, top.tag, ambiguous


def deferred(catalog, text):
    tokens = tuple(norm(text).split())
    words = list(tokens)
    # A configured device or room called «звонок» is not a trigger.
    for i, j, _, _ in catalog.mentions(tokens):
        words[i:j] = ['объект'] * (j - i)
    if DELAY.search(' '.join(words)):
        return 'delay'
    cue = completed = future = False
    for i, w in enumerate(words):
        lemma, tag, ambiguous = form(w)
        prev = words[i - 1] if i else ''
        if lemma in ('дождаться', 'выждать', 'подождать') and 'past' not in tag:
            return 'delay'
        if tag.POS == 'GRND' and 'perf' in tag:
            return 'prerequisite'
        if prev == 'по' and ('sing' in tag or 'ADJF' in tag):
            return 'event'
        if prev in ('с', 'со', 'под', 'от') and (
                'Anum' in tag or 'Apro' in tag or lemma in CUES or
                prev in ('с', 'со') and lemma.endswith(('ание', 'ение'))):
            return 'event'
        if lemma in CUES and prev != 'жду':
            cue = True
        if tag.POS != 'VERB' or w in ('будь', 'будьте', 'давай', 'давайте'):
            continue
        if 'past' in tag and lemma != 'мочь':
            completed = True
        # A future event before a second request is different from «Откроешь?».
        if future and ('impr' in tag or {'futr', '2per'} in tag):
            return 'prerequisite'
        if 'futr' in tag and not ambiguous and ('2per' in tag or {'1per', 'sing'} in tag):
            if lemma not in ('смочь', 'помочь') and words[i + 1:i + 2] != ['одолжение']:
                future = True
    return 'cue' if cue and not completed else ''


def propose(catalog, model, text):
    s = norm(text.replace("%", " процент ").replace("°", " градус "))
    mode = eligibility(s)
    if mode in ("unsafe", "veto"):
        return reject(mode)
    if mode and not ("?" in text or READ_REQUEST.search(s) or re.search(r"\b(?:ли|или|либо|сейчас)\b", s)):
        return reject("veto")
    reason, choices, canon, read_only = resolve(catalog, text)
    if reason:
        return reject(reason)
    act, conf = model.select(canon)
    if act == "reject":
        return reject("intent")
    if not model.limit <= conf <= 1:
        return reject("confidence")
    devices = [catalog.devices[i] for i in choices]
    if any(act not in d["ops"] for d in devices):
        return reject("capability")
    dev = devices[0]
    if act == "status":
        if len(choices) != 1:
            return reject("multi")
        # Inflected units of a reading are normalized only in this branch.
        reading = re.sub(r"\b(процент|градус|оборот)ах\b", r"\1ов", canon, flags=re.I)
        if re.search(r"\d", canon) and not checked_value(reading, dev):
            return reject("quantity")
        return Decision("status", dev["id"])
    if mode or read_only or READ_REQUEST.search(s):
        return reject("read_only")
    if not requested(norm(canon), "?" in text):
        return reject("no_request")
    # Never turn a direction conflict into an opposite action.
    if (act == "inc" and re.search(r"\b(?:менее|меньше|ниже|слабее|медленнее)\b", s) or
            act == "dec" and re.search(r"\b(?:более|больше|выше|сильнее|быстрее)\b", s)):
        return reject("contradiction")
    if re.search(r'[«»“”"]', text) or re.search(
            r"\b(?:и|затем|сначала|далее|а еще|одновременно|а потом)\b", s.replace("взять и ", "")):
        return reject("compound")
    if act != "set" and re.search(r"\d", canon):
        return reject("unexpected_number")
    if len(choices) > 1:
        if (act in ("on", "off") and len(choices) == 2 and dev["name"] == devices[1]["name"]
                and dev["room"] != devices[1]["room"]):
            # A request to clarify ends this turn. No target is saved for reuse.
            return Decision("ask", why="ask")
        return reject("multi")
    if act == "set":
        arg = checked_value(canon, dev)
        if not arg or AMBIGUOUS.search(s) or RELATIVE.search(s):
            return reject("quantity")
        return Decision(act, dev["id"], *arg)
    return Decision(act, dev["id"])


def check_cycle(catalog, model, text, result):
    folded = text.lower().replace("ё", "е")
    hits = []
    for match in CYCLE_WORD.finditer(folded):
        direction, imperative = cue(match[0])
        if direction:
            hits.append((direction, imperative, match.start()))
    if not hits or all(d == result.action for d, _, _ in hits):
        return result
    if len(hits) != 1:
        return reject("direction")
    expected, imperative, offset = hits[0]
    if not imperative or not prepared(folded[:offset]):
        return reject("direction")
    # After a completed preparation, recheck the full command suffix independently.
    again = propose(catalog, model, text[offset:])
    if again.action != expected or again.device != result.device:
        return reject("direction")
    return Decision(expected, again.device, why="rechecked")


def predict(catalog, model, text):
    if not isinstance(text, str) or not 0 < len(text.encode()) <= LIMIT:
        return reject("invalid")
    if AUTH.search(norm(text)):
        return reject("authorization")
    result = propose(catalog, model, text)
    if result.action in ("start", "stop"):
        result = check_cycle(catalog, model, text, result)
    if result.action not in ("reject", "status"):
        why = deferred(catalog, text)
        if why:
            return reject(why)
    return result
