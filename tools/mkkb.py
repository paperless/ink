#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generates src/kb_tables.h: the on-screen keyboards. mkkb.py > src/kb_tables.h

A key is any UTF-8 text; keys in a row are separated by spaces. Each keyboard has pages:
0 letters, 1 numbers, 2 symbols, 3+ accents. A page has three rows and, optionally, three rows for
shift. `top` is a row that stays above the letters, for the vowel signs of Indian scripts: those
scripts type a sign after nearly every consonant, so it can't be behind a key.

The nine Indian scripts come from one template: Unicode placed them at the same offsets from ISCII.
Add keyboards at the end only: the choice is saved as a number.
"""
import sys, unicodedata as U

LATIN_NUM = ["1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) $ & @", ". , ? ! ' \" #"]
LATIN_SYM = ["[ ] { } < > ^ * + =", "_ \\ | ~ % ` ; : /", "- . , ' \" @ #"]

def up(rows):
    out = []
    for r in rows:
        keys = []
        for k in r.split(' '):
            u = k.upper()
            # ß has no capital, and µ's is a Greek letter that looks like M
            keys.append(k if len(u) != len(k) or k == 'µ' else u)
        out.append(' '.join(keys))
    return out

def page(rows, upper=None, label=None):
    return dict(rows=rows, upper=upper, label=label)

def page_cased(rows, label=None):
    return page(rows, up(rows), label)

def num(r1, r2, r3):
    return page([r1, r2, r3])

LATIN_ACCENTS = [
    page_cased(["à á â ã ä å æ ç è é", "ê ë ì í î ï ñ ò ó", "ô õ ö ø ù ú û"], "àé"),
    page_cased(["ü ý ÿ ß œ š ž € £ ¥", "¿ ¡ « » ° § µ © „", "“ ” ‘ ’ – — …"], "üß€"),
    page_cased(["ā ă ą ć č ď đ ē ė ę", "ě ğ ı ī į ł ń ň ő", "ō ř ś ş ș ť ț ů ū"], "āčł"),
    # Vietnamese: the vowels here and the tones after them
    page_cased(["ű ų ź ż ơ ư ð þ ħ ŧ", "̀ ́ ̉ ̃ ̣", ""], "ơư"),
    # Maltese, Latvian, Slovak, Welsh, Esperanto, Azerbaijani
    page_cased(["ċ ġ ģ ķ ļ ņ ĺ ľ ŕ ŀ", "ŵ ŷ ĉ ĝ ĥ ĵ ŝ ŭ ŋ", "ə"], "ġķŵ"),
]
KBS = []
def kb(name, en, pages, ime="KB_IME_NONE", region=-1, rtl=0, urdu=0, top=None):
    KBS.append(dict(name=name, en=en, pages=pages, ime=ime, region=region, rtl=rtl, urdu=urdu, top=top))

QWERTY = ["q w e r t y u i o p", "a s d f g h j k l", "z x c v b n m"]
kb("English", "and other Latin", [page_cased(QWERTY), num(*LATIN_NUM), num(*LATIN_SYM)] + LATIN_ACCENTS)

CYR_MORE = [page_cased(["ё ъ ы э і ї є ґ ў", "ј љ њ ћ ђ џ ѓ ќ ѕ", "« » „ “ — № …"], "ёъ")]
kb("Русский", "Russian", [page_cased(["й ц у к е н г ш щ з х ъ", "ф ы в а п р о л д ж э", "я ч с м и т ь б ю"]),
    num(*LATIN_NUM), num(*LATIN_SYM)] + CYR_MORE)
kb("Українська", "Ukrainian", [page_cased(["й ц у к е н г ш щ з х ї", "ф і в а п р о л д ж є", "я ч с м и т ь б ю"]),
    num("1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) ₴ & @", ". , ? ! ' \" #"), num(*LATIN_SYM)] + [page_cased(["ґ ё ъ ы э ў", "ј љ њ ћ ђ џ ѓ ќ ѕ", "« » „ “ — № …"], "ґё")])

kb("Ελληνικά", "Greek", [page(["ς ε ρ τ υ θ ι ο π", "α σ δ φ γ η ξ κ λ", "ζ χ ψ ω β ν μ"],
                              [": Ε Ρ Τ Υ Θ Ι Ο Π", "Α Σ Δ Φ Γ Η Ξ Κ Λ", "Ζ Χ Ψ Ω Β Ν Μ"]),
    num("1 2 3 4 5 6 7 8 9 0", "- / : · ( ) € & @", ". , ; ! ' \" #"), num(*LATIN_SYM),
    page_cased(["ά έ ή ί ό ύ ώ ϊ ϋ", "ΐ ΰ « » — …", ""], "άέ")])

kb("עברית", "Hebrew", [page(["ק ר א ט ו ן ם פ", "ש ד ג כ ע י ח ל ך ף", "ז ס ב ה נ מ צ ת ץ"],
                            ["ְ ֱ ֲ ֳ ִ ֵ ֶ ַ", "ָ ֹ ֻ ּ ׁ ׂ", "־ ׳ ״ ₪"]),
    num("1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) ₪ & @", ". , ? ! ' \" #"), num(*LATIN_SYM)], rtl=1)

ARABIC_D = "١ ٢ ٣ ٤ ٥ ٦ ٧ ٨ ٩ ٠"
PERSIAN_D = "۱ ۲ ۳ ۴ ۵ ۶ ۷ ۸ ۹ ۰"
HARAKAT = "َ ِ ُ ً ٍ ٌ ّ ْ"
ZWNJ = "‌"
kb("العربية", "Arabic", [page(["ض ص ث ق ف غ ع ه خ ح ج", "ش س ي ب ل ا ت ن م ك ط", "ذ ء ؤ ر ى ة و ز ظ د"],
                               [HARAKAT, "أ إ آ ئ لا ـ", "ٓ ٔ ٰ ،"]),
    num(ARABIC_D, "- / : ؛ ( ) ٪ & @", ". ، ؟ ! « » \""), num("1 2 3 4 5 6 7 8 9 0", "[ ] { } < > * + =", "_ \\ | ~ % # ^")], rtl=1)
kb("فارسی", "Persian", [page(["ض ص ث ق ف غ ع ه خ ح ج چ", "ش س ی ب ل ا ت ن م ک گ", "ظ ط ز ر ذ د پ و"],
                              [HARAKAT, "آ أ إ ئ ء ؤ ژ", "ة ي ك " + ZWNJ + " ،"]),
    num(PERSIAN_D, "- / : ؛ ( ) ٪ & @", ". ، ؟ ! « » \""), num("1 2 3 4 5 6 7 8 9 0", "[ ] { } < > * + =", "_ \\ | ~ % # ^")], rtl=1)
# Urdu phonetic: a letter sits on the Latin key that sounds like it, as on Urdu phones and CRULP's layout.
# Shift gives the retroflex and other forms of that sound.
kb("اردو", "Urdu", [page(["ق و ع ر ت ے ء ی ہ پ", "ا س د ف گ ھ ج ک ل", "ز ش چ ط ب ن م"],
                         ["ً ؤ ٰ ڑ ٹ ۓ ئ ِ ۃ ُ", "آ ص ڈ أ غ ح ض خ ّ", "ذ ژ ث ظ َ ں ۂ"]),
    num(PERSIAN_D, "- / : ؛ ( ) ٪ & @", "۔ ، ؟ ! « » " + ZWNJ), num("1 2 3 4 5 6 7 8 9 0", "[ ] { } < > * + =", "_ \\ | ~ % # \"")], rtl=1, urdu=1)

ZH_NUM = num("1 2 3 4 5 6 7 8 9 0", "， 。 ？ ！ ： ； 、 “ ”", "（ ） 《 》 … — ·")
kb("简体中文", "Chinese, pinyin", [page_cased(QWERTY), ZH_NUM, num(*LATIN_SYM)], ime="KB_IME_PINYIN", region="SH_CJK_SC")
ZHT_NUM = num("1 2 3 4 5 6 7 8 9 0", "， 。 ？ ！ ： ； 、 「 」", "（ ） 《 》 … — ·")
kb("繁體中文", "Chinese, pinyin", [page_cased(QWERTY), ZHT_NUM, num(*LATIN_SYM)], ime="KB_IME_PINYIN_T", region="SH_CJK_TC")
kb("日本語", "Japanese, romaji", [page_cased(QWERTY), num("1 2 3 4 5 6 7 8 9 0", "、 。 ？ ！ ： ・ ー 「 」", "（ ） 『 』 … 〜 -"), num(*LATIN_SYM)],
   ime="KB_IME_ROMAJI", region="SH_CJK_JP")
kb("한국어", "Korean", [page(["ㅂ ㅈ ㄷ ㄱ ㅅ ㅛ ㅕ ㅑ ㅐ ㅔ", "ㅁ ㄴ ㅇ ㄹ ㅎ ㅗ ㅓ ㅏ ㅣ", "ㅋ ㅌ ㅊ ㅍ ㅠ ㅜ ㅡ"],
                          ["ㅃ ㅉ ㄸ ㄲ ㅆ ㅛ ㅕ ㅑ ㅒ ㅖ", "ㅁ ㄴ ㅇ ㄹ ㅎ ㅗ ㅓ ㅏ ㅣ", "ㅋ ㅌ ㅊ ㅍ ㅠ ㅜ ㅡ"]),
    num(*LATIN_NUM), num(*LATIN_SYM)], ime="KB_IME_HANGUL", region="SH_CJK_KR")

# ---- Indian scripts ----
CONS = [0x15,0x16,0x17,0x18,0x19, 0x1A,0x1B,0x1C,0x1D,0x1E, 0x1F,0x20,0x21,0x22,0x23,
        0x24,0x25,0x26,0x27,0x28, 0x2A,0x2B,0x2C,0x2D,0x2E, 0x2F,0x30,0x32,0x35, 0x36,0x37,0x38,0x39]
EXTRA_CONS = [0x33,0x34,0x31,0x29]
VOWELS = [0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0E,0x0F,0x10,0x12,0x13,0x14]
ZWJ = "‍"

def assigned(cp): return U.category(chr(cp)) != 'Cn'

def split(keys, row3=10):
    """Fill three rows evenly, the third no wider than what fits between shift and backspace."""
    n = len(keys)
    r3 = min(row3, n // 3 if n % 3 == 0 else n // 3 + 1)
    r1 = (n - r3 + 1) // 2
    return [' '.join(keys[:r1]), ' '.join(keys[r1:n - r3]), ' '.join(keys[n - r3:])]

def indic(name, en, base, signs, native=(), extra_shift=(), danda=True):
    """native: consonants beyond the classic 33 that this language uses all the time, so not behind shift."""
    c = lambda o: chr(base + o)
    letter = lambda o: assigned(base + o) and U.category(c(o)) == 'Lo'
    cons = [c(o) for o in CONS if letter(o)] + [c(o) for o in native if letter(o)]
    more = [c(o) for o in EXTRA_CONS if o not in native and letter(o)]
    vow = [c(o) for o in VOWELS if letter(o)]
    shift = vow + list(extra_shift) + more + (["।"] if danda else []) + [ZWNJ, ZWJ]
    digits = ' '.join(chr(base + 0x66 + i) for i in list(range(1, 10)) + [0])
    top = ' '.join(c(o) for o in signs)
    kb(name, en, [page(split(cons), split(shift)),
        num("1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) ₹ & @", ". , ? ! ' \" #"),
        num(digits, "[ ] { } < > * + =", "_ \\ | ~ % ^ `")], top=top)

NORTH = [0x3E,0x3F,0x40,0x41,0x42,0x43,0x47,0x48,0x4B,0x4C,0x4D,0x02]
SOUTH = [0x3E,0x3F,0x40,0x41,0x42,0x46,0x47,0x48,0x4A,0x4B,0x4C,0x4D,0x02]
indic("हिन्दी · मराठी", "Hindi, Marathi", 0x900, NORTH, native=[0x33], extra_shift=["ँ", "ः", "़", "क्ष", "त्र", "ज्ञ", "श्र", "ॐ", "ड़", "ढ़"])
indic("বাংলা", "Bengali", 0x980, NORTH, extra_shift=["ঁ", "ঃ", "়", "ড়", "ঢ়", "য়", "ৎ"])
indic("தமிழ்", "Tamil", 0xB80, [0x3E,0x3F,0x40,0x41,0x42,0x46,0x47,0x48,0x4A,0x4B,0x4C,0x4D], native=[0x34,0x33,0x31,0x29], extra_shift=["ஃ", "ஶ்ரீ", "க்ஷ"], danda=False)
indic("తెలుగు", "Telugu", 0xC00, SOUTH, native=[0x33,0x31], extra_shift=["ృ", "ః", "ఁ"])
indic("ગુજરાતી", "Gujarati", 0xA80, NORTH, native=[0x33], extra_shift=["ઁ", "ઃ", "઼", "ઍ", "ઑ", "ૅ", "ૉ", "ક્ષ", "જ્ઞ"])
indic("ಕನ್ನಡ", "Kannada", 0xC80, SOUTH, native=[0x33], extra_shift=["ೃ", "ಃ"])
indic("മലയാളം", "Malayalam", 0xD00, [0x3E,0x3F,0x40,0x41,0x42,0x43,0x46,0x47,0x48,0x4A,0x4B,0x4D,0x02],
      native=[0x33,0x34,0x31], extra_shift=["ൌ", "ഃ", "ൺ", "ൻ", "ർ", "ൽ", "ൾ"], danda=False)
indic("ਪੰਜਾਬੀ", "Punjabi", 0xA00, [0x3E,0x3F,0x40,0x41,0x42,0x47,0x48,0x4B,0x4C,0x4D,0x02,0x70,0x71],
      extra_shift=["਼", "ਸ਼", "ਖ਼", "ਗ਼", "ਜ਼", "ਫ਼", "ਲ਼", "ੜ"])
indic("ଓଡ଼ିଆ", "Odia", 0xB00, NORTH, native=[0x33], extra_shift=["ଁ", "ଃ", "଼", "ଡ଼", "ଢ଼", "ୟ", "ୱ"])

# ---- more of Europe. Added here, at the end, because the choice is saved as a number; KB_ORDER shows them
# beside their neighbours. Bulgarian is the phonetic layout people type on; the others are their standard ones.
kb("Български", "Bulgarian", [page_cased(["я в е р т ъ у и о п ш щ", "а с д ф г х й к л ч ю", "з ь ц ж б н м"]),
    num(*LATIN_NUM), num(*LATIN_SYM), page_cased(["ѝ ѣ ѫ ы э", "« » „ “ — № …", ""], "ѝѣ")])
kb("Српски", "Serbian", [page_cased(["љ њ е р т з у и о п ш ђ ж", "а с д ф г х ј к л ч ћ", "џ ц в б н м"]),
    num(*LATIN_NUM), num(*LATIN_SYM), page_cased(["ѐ ѝ « » „ “ ” — …", "", ""], "ѐѝ")])
kb("Македонски", "Macedonian", [page_cased(["љ њ е р т ѕ у и о п ш ѓ ж", "а с д ф г х ј к л ч ќ", "з џ ц в б н м"]),
    num(*LATIN_NUM), num(*LATIN_SYM), page_cased(["ѐ ѝ « » „ “ ” — …", "", ""], "ѐѝ")])
kb("Беларуская", "Belarusian", [page_cased(["й ц у к е н г ш ў з х ’", "ф ы в а п р о л д ж э", "я ч с м і т ь б ю"]),
    num(*LATIN_NUM), num(*LATIN_SYM), page_cased(["ё « » „ “ — № …", "", ""], "ё")])
# Armenian phonetic: 39 letters for 37 keys, so the two rarest sit on the next page
kb("Հայերեն", "Armenian", [page_cased(["ք ո ե ռ տ ը ւ ի օ պ խ ծ շ", "ա ս դ գ հ յ կ լ թ փ է չ ճ", "զ ղ ց վ բ ն մ ր ջ ձ և"]),
    num("1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) ֏ & @", "։ , ՝ ՞ ՛ « »"), num(*LATIN_SYM),
    page_cased(["ֆ ժ", "։ ՝ ՞ ՛ ՜ ՚", "« » — …"], "ֆժ")])
# Georgian has no case: shift gives the other letters, as on its standard layout
kb("ქართული", "Georgian", [page(["ქ წ ე რ ტ ყ უ ი ო პ", "ა ს დ ფ გ ჰ ჯ კ ლ", "ზ ხ ც ვ ბ ნ მ"],
                                ["ქ ჭ ე ღ თ ყ უ ი ო პ", "ა შ დ ფ გ ჰ ჟ კ ლ", "ძ ხ ჩ ვ ბ ნ მ"]),
    num("1 2 3 4 5 6 7 8 9 0", "- / : ; ( ) ₾ & @", ". , ? ! ' \" #"), num(*LATIN_SYM)])

# The order the chooser shows them in. Numbers are positions in KBS, which are saved.
ORDER_EN = ["and other Latin", "Russian", "Ukrainian", "Bulgarian", "Serbian", "Macedonian", "Belarusian", "Greek", "Armenian", "Georgian", "Hebrew"]
_rest = [i for i, k in enumerate(KBS) if k['en'] not in ORDER_EN]
KB_ORDER = [next(i for i, k in enumerate(KBS) if k['en'] == e) for e in ORDER_EN] + _rest
if sorted(KB_ORDER) != list(range(len(KBS))): sys.exit("KB_ORDER is not every keyboard once")

# ---- what must be reachable, or the generator refuses ----
def keys_of(k):
    s = set()
    for p in k['pages']:
        for r in p['rows'] + (p['upper'] or []):
            s.update(r.split(' '))
    if k['top']: s.update(k['top'].split(' '))
    return s

REQUIRED = {
 "Russian": "абвгдеёжзийклмнопрстуфхцчшщъыьэюя",
 "Ukrainian": "абвгґдеєжзиіїйклмнопрстуфхцчшщьюя",
 "Greek": "αβγδεζηθικλμνξοπρστυφχψωςάέήίόύώ",
 "Bulgarian": "абвгдежзийклмнопрстуфхцчшщъьюя",
 "Serbian": "абвгдђежзијклљмнњопрстћуфхцчџш",
 "Macedonian": "абвгдѓежзѕијклљмнњопрстќуфхцчџш",
 "Belarusian": "абвгдеёжзійклмнопрстуўфхцчшыьэюя’",
 "Armenian": "աբգդեզէըթժիլխծկհձղճմյնշոչպջռսվտրցւփքևօֆ",
 "Georgian": "აბგდევზთიკლმნოპჟრსტუფქღყშჩცძწჭხჯჰ",
 # every alphabet offered for translation that is written in Latin letters
 "and other Latin": "aàáâãäåæbcçćčdďđeèéêëēėęěfgğġģhĥħiìíîïıīįjĵkķlĺļľłmnñńņňŋoòóôõöőøœpqrŕřsßśşșšŝtťțuùúûüūůűųŭvwŵxyýÿŷzźżžðþəċĉĝ",
 "Hebrew": "אבגדהוזחטיכךלמםנןסעפףצץקרשת",
 "Arabic": "ءآأؤإئابةتثجحخدذرزسشصضطظعغفقكلمنهوىي",
 "Persian": "آابپتثجچحخدذرزژسشصضطظعغفقکگلمنوهی",
 "Urdu": "آابپتٹثجچحخدڈذرڑزژسشصضطظعغفقکگلمنںوہھءیے",
 "Korean": "ㄱㄴㄷㄹㅁㅂㅅㅇㅈㅊㅋㅌㅍㅎㄲㄸㅃㅆㅉㅏㅐㅑㅒㅓㅔㅕㅖㅗㅛㅜㅠㅡㅣ",
 "Hindi, Marathi": "अआइईउऊऋएऐओऔकखगघङचछजझञटठडढणतथदधनपफबभमयरलवशषसहळािीुूृेैोौ्ंँः़",
 "Bengali": "অআইঈউঊঋএঐওঔকখগঘঙচছজঝঞটঠডঢণতথদধনপফবভমযরলশষসহড়ঢ়য়ৎািীুূৃেৈোৌ্ংঁঃ়",
 "Tamil": "அஆஇஈஉஊஎஏஐஒஓஔகஙசஞடணதநபமயரலவழளறனஜஷஸஹாிீுூெேைொோௌ்ஃ",
 "Telugu": "అఆఇఈఉఊఋఎఏఐఒఓఔకఖగఘఙచఛజఝఞటఠడఢణతథదధనపఫబభమయరఱలళవశషసహాిీుూృెేైొోౌ్ంఁః",
 "Gujarati": "અઆઇઈઉઊઋએઐઓઔકખગઘઙચછજઝઞટઠડઢણતથદધનપફબભમયરલળવશષસહાિીુૂૃેૈોૌ્ંઁઃ઼",
 "Kannada": "ಅಆಇಈಉಊಋಎಏಐಒಓಔಕಖಗಘಙಚಛಜಝಞಟಠಡಢಣತಥದಧನಪಫಬಭಮಯರಱಲಳವಶಷಸಹಾಿೀುೂೃೆೇೈೊೋೌ್ಂಃ",
 "Malayalam": "അആഇഈഉഊഋഎഏഐഒഓഔകഖഗഘങചഛജഝഞടഠഡഢണതഥദധനപഫബഭമയരറലളഴവശഷസഹാിീുൂൃെേൈൊോൌ്ംഃൺൻർൽൾ",
 "Punjabi": "ਅਆਇਈਉਊਏਐਓਔਕਖਗਘਙਚਛਜਝਞਟਠਡਢਣਤਥਦਧਨਪਫਬਭਮਯਰਲਵਸਹੜਾਿੀੁੂੇੈੋੌ੍ਂੰੱ਼",
 "Odia": "ଅଆଇଈଉଊଋଏଐଓଔକଖଗଘଙଚଛଜଝଞଟଠଡଢଣତଥଦଧନପଫବଭମଯରଲଳଶଷସହୟୱାିୀୁୂୃେୈୋୌ୍ଂଁଃ଼",
}
for k in KBS:
    need = REQUIRED.get(k['en'])
    if need:
        have = ''.join(keys_of(k))
        miss = [c for c in need if c not in have]
        if miss: sys.exit(f"{k['en']}: no key for {' '.join(miss)}")
    for p in k['pages']:
        for rows in (p['rows'], p['upper'] or []):
            for i, r in enumerate(rows):
                n = len(r.split(' ')) if r else 0
                if n > (11 if i == 2 else 13): sys.exit(f"{k['en']}: row too long: {r}")

# ---- romaji ----
GOJU = dict(zip("a i u e o".split(), "あいうえお"))
ROWS = {'k':"かきくけこ",'g':"がぎぐげご",'s':"さしすせそ",'z':"ざじずぜぞ",'t':"たちつてと",'d':"だぢづでど",'n':"なにぬねの",
        'h':"はひふへほ",'b':"ばびぶべぼ",'p':"ぱぴぷぺぽ",'m':"まみむめも",'y':"や\0ゆ\0よ",'r':"らりるれろ",'w':"わ\0\0\0を",'l':"ぁぃぅぇぉ",'x':"ぁぃぅぇぉ"}
R = [(k, v) for k, v in GOJU.items()]
for c, kana in ROWS.items():
    for v, ch in zip("aiueo", kana):
        if ch != "\0": R.append((c + v, ch))
YOON = {'ky':'き','gy':'ぎ','sh':'し','sy':'し','j':'じ','jy':'じ','zy':'じ','ch':'ち','ty':'ち','cy':'ち','dy':'ぢ','ny':'に','hy':'ひ','by':'び','py':'ぴ','my':'み','ry':'り'}
for c, ch in YOON.items():
    for v, s in (('a','ゃ'),('u','ゅ'),('o','ょ')): R.append((c + v, ch + s))
for c, ch in (('sh','し'),('ch','ち'),('j','じ')):
    R += [(c + 'i', ch), (c + 'e', ch + 'ぇ')]
R += [('tsu','つ'),('fu','ふ'),('fa','ふぁ'),('fi','ふぃ'),('fe','ふぇ'),('fo','ふぉ'),('va','ゔぁ'),('vi','ゔぃ'),('vu','ゔ'),('ve','ゔぇ'),('vo','ゔぉ'),
      ('tsa','つぁ'),('tsi','つぃ'),('tse','つぇ'),('tso','つぉ'),('ti','ち'),('tu','つ'),('si','し'),('zi','じ'),('di','ぢ'),('du','づ'),('hu','ふ'),
      ('thi','てぃ'),('dhi','でぃ'),('xtu','っ'),('ltu','っ'),('xya','ゃ'),('xyu','ゅ'),('xyo','ょ'),('lya','ゃ'),('lyu','ゅ'),('lyo','ょ'),('xn','ん'),('nn','ん'),("n'",'ん'),('-','ー')]
R = sorted(dict(R).items())

def cstr(s):
    if s is None: return "0"
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

out = ["/* Generated by tools/mkkb.py. */"]
out.append("static const KbDef KB_DEFS[] = {")
for k in KBS:
    out.append(f"  {{ {cstr(k['name'])}, {cstr(k['en'])}, {k['ime']}, {k['region']}, {k['rtl']}, {k['urdu']}, {cstr(k['top'])}, {len(k['pages'])}, {{")
    for p in k['pages']:
        rows = ', '.join(cstr(r) for r in p['rows'])
        ups = ', '.join(cstr(r) for r in p['upper']) if p['upper'] else '0, 0, 0'
        out.append(f"    {{ {{ {rows} }}, {{ {ups} }}, {cstr(p['label'])} }},")
    out.append("  } },")
out.append("};")
out.append("static const signed char KB_ORDER[] = { " + ", ".join(map(str, KB_ORDER)) + " };")
out.append("static const struct { const char *r, *k; } ROMAJI[] = {")
out += [f"  {{ {cstr(a)}, {cstr(b)} }}," for a, b in R]
out.append("};")
print('\n'.join(out))
