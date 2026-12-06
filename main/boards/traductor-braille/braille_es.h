// Signografia basica del Braille espanol (ONCE / Comision Braille Espanola).
// Un patron es un byte: bit 0 = punto 1 ... bit 5 = punto 6.
// Misma tabla que Tabla_Braille_FryIA.xlsx.

#ifndef _BRAILLE_ES_H_
#define _BRAILLE_ES_H_

#include <cstdint>
#include <string>
#include <vector>
#include <cstring>

#define BR(p1, p2, p3, p4, p5, p6) \
    (uint8_t)((p1) | ((p2) << 1) | ((p3) << 2) | ((p4) << 3) | ((p5) << 4) | ((p6) << 5))

enum TipoBraille : uint8_t { kLetra, kPuntuacion };

struct SignoBraille {
    uint8_t puntos;
    const char* minuscula;
    const char* mayuscula;
    const char* hablado;
    TipoBraille tipo;
};

static const SignoBraille kSignosBraille[] = {
    // Letras a-j (tambien digitos 1-0 despues del prefijo de numero)
    {BR(1,0,0,0,0,0), "a", "A", "a", kLetra},
    {BR(1,1,0,0,0,0), "b", "B", "be", kLetra},
    {BR(1,0,0,1,0,0), "c", "C", "ce", kLetra},
    {BR(1,0,0,1,1,0), "d", "D", "de", kLetra},
    {BR(1,0,0,0,1,0), "e", "E", "e", kLetra},
    {BR(1,1,0,1,0,0), "f", "F", "efe", kLetra},
    {BR(1,1,0,1,1,0), "g", "G", "ge", kLetra},
    {BR(1,1,0,0,1,0), "h", "H", "hache", kLetra},
    {BR(0,1,0,1,0,0), "i", "I", "i", kLetra},
    {BR(0,1,0,1,1,0), "j", "J", "jota", kLetra},
    {BR(1,0,1,0,0,0), "k", "K", "ka", kLetra},
    {BR(1,1,1,0,0,0), "l", "L", "ele", kLetra},
    {BR(1,0,1,1,0,0), "m", "M", "eme", kLetra},
    {BR(1,0,1,1,1,0), "n", "N", "ene", kLetra},
    {BR(1,0,1,0,1,0), "o", "O", "o", kLetra},
    {BR(1,1,1,1,0,0), "p", "P", "pe", kLetra},
    {BR(1,1,1,1,1,0), "q", "Q", "cu", kLetra},
    {BR(1,1,1,0,1,0), "r", "R", "erre", kLetra},
    {BR(0,1,1,1,0,0), "s", "S", "ese", kLetra},
    {BR(0,1,1,1,1,0), "t", "T", "te", kLetra},
    {BR(1,0,1,0,0,1), "u", "U", "u", kLetra},
    {BR(1,1,1,0,0,1), "v", "V", "uve", kLetra},
    {BR(0,1,0,1,1,1), "w", "W", "uve doble", kLetra},
    {BR(1,0,1,1,0,1), "x", "X", "equis", kLetra},
    {BR(1,0,1,1,1,1), "y", "Y", "ye", kLetra},
    {BR(1,0,1,0,1,1), "z", "Z", "zeta", kLetra},
    {BR(1,1,0,1,1,1), "\xC3\xB1", "\xC3\x91", "e\xC3\xB1" "e", kLetra},          // n con tilde
    {BR(1,1,1,0,1,1), "\xC3\xA1", "\xC3\x81", "a con tilde", kLetra},            // a con tilde
    {BR(0,1,1,1,0,1), "\xC3\xA9", "\xC3\x89", "e con tilde", kLetra},            // e con tilde
    {BR(0,0,1,1,0,0), "\xC3\xAD", "\xC3\x8D", "i con tilde", kLetra},            // i con tilde
    {BR(0,0,1,1,0,1), "\xC3\xB3", "\xC3\x93", "o con tilde", kLetra},            // o con tilde
    {BR(0,1,1,1,1,1), "\xC3\xBA", "\xC3\x9A", "u con tilde", kLetra},            // u con tilde
    {BR(1,1,0,0,1,1), "\xC3\xBC", "\xC3\x9C", "u con dieresis", kLetra},         // u con dieresis
    // Puntuacion
    {BR(0,0,1,0,0,0), ".", ".", "punto", kPuntuacion},
    {BR(0,1,0,0,0,0), ",", ",", "coma", kPuntuacion},
    {BR(0,1,1,0,0,0), ";", ";", "punto y coma", kPuntuacion},
    {BR(0,1,0,0,1,0), ":", ":", "dos puntos", kPuntuacion},
    {BR(0,1,0,0,0,1), "?", "?", "interrogacion", kPuntuacion},
    {BR(0,1,1,0,1,0), "!", "!", "exclamacion", kPuntuacion},
    {BR(0,1,1,0,0,1), "\"", "\"", "comillas", kPuntuacion},
    {BR(1,1,0,0,0,1), "(", "(", "abre parentesis", kPuntuacion},
    {BR(0,0,1,1,1,0), ")", ")", "cierra parentesis", kPuntuacion},
    {BR(0,0,1,0,0,1), "-", "-", "guion", kPuntuacion},
};

static const uint8_t kPrefijoNumero = BR(0,0,1,1,1,1);     // 3-4-5-6
static const uint8_t kPrefijoMayuscula = BR(0,0,0,1,0,1);  // 4-6

static const char* const kDigitosHablados[] = {
    "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve", "cero"};

struct ResultadoBraille {
    bool reconocido = false;
    bool prefijo = false;      // prefijo de numero o de mayuscula: no se escribe ni se dice
    std::string texto;         // lo que se agrega al texto escrito
    std::string hablado;       // lo que se diria en voz alta
};

// Traduce celda por celda, recordando los prefijos de numero y mayuscula.
class TraductorBraille {
private:
    bool numero_ = false;
    bool mayus_sig_ = false;   // la siguiente letra va en mayuscula
    bool mayus_pal_ = false;   // toda la palabra en mayusculas (prefijo doble)

public:
    void Reiniciar() { numero_ = mayus_sig_ = mayus_pal_ = false; }
    bool ModoNumero() const { return numero_; }

    // El espacio termina el modo numero y las mayusculas
    void Espacio() { numero_ = mayus_sig_ = mayus_pal_ = false; }

    // Que caracter daria esta combinacion, sin cambiar el estado (vista previa)
    ResultadoBraille Previsualizar(uint8_t puntos) const {
        TraductorBraille copia = *this;
        return copia.Procesar(puntos);
    }

    // Texto corto para mostrar en pantalla (los prefijos se muestran como simbolo)
    static std::string Mostrar(const ResultadoBraille& r, uint8_t puntos) {
        if (r.prefijo) return (puntos & 0x3F) == kPrefijoNumero ? "#" : "^";
        return r.texto;
    }

    ResultadoBraille Procesar(uint8_t puntos) {
        ResultadoBraille r;
        puntos &= 0x3F;
        if (puntos == 0) return r;

        if (puntos == kPrefijoNumero) {
            numero_ = true;
            r.reconocido = r.prefijo = true;
            r.hablado = "numero";
            return r;
        }
        if (puntos == kPrefijoMayuscula) {
            if (mayus_sig_) { mayus_pal_ = true; mayus_sig_ = false; }
            else mayus_sig_ = true;
            r.reconocido = r.prefijo = true;
            r.hablado = "mayuscula";
            return r;
        }
        if (numero_) {
            for (int i = 0; i < 10; i++) {          // a-j -> 1..9, 0
                if (kSignosBraille[i].puntos == puntos) {
                    r.reconocido = true;
                    r.texto = std::string(1, (char)('0' + (i + 1) % 10));
                    r.hablado = kDigitosHablados[i];
                    return r;
                }
            }
            // Punto y coma siguen dentro del numero (separadores); lo demas lo termina
            if (puntos != BR(0,0,1,0,0,0) && puntos != BR(0,1,0,0,0,0)) numero_ = false;
        }
        for (const auto& s : kSignosBraille) {
            if (s.puntos != puntos) continue;
            r.reconocido = true;
            r.hablado = s.hablado;
            if (s.tipo == kLetra) {
                bool mayus = mayus_sig_ || mayus_pal_;
                r.texto = mayus ? s.mayuscula : s.minuscula;
                mayus_sig_ = false;
            } else {
                r.texto = s.minuscula;
                mayus_pal_ = false;
            }
            return r;
        }
        r.texto = "?";   // combinacion que no esta en la tabla
        return r;
    }
};

// ---------------- Texto -> Braille (Modo Lectura) ----------------
// Las dos celdas se usan juntas: cada paso muestra hasta dos caracteres de la
// misma silaba, para que la frase se lea por silabas ("ho" "la", "ten" -> "te" "n").
//  - Una silaba de 1 o 2 caracteres ocupa un paso; una de 3 o 4 se reparte en dos.
//  - Mayuscula y numero llevan prefijo: prefijo y caracter van siempre juntos en
//    el mismo paso (el prefijo nunca queda solo en la celda 2).
//  - Los numeros se muestran de dos en dos digitos; la puntuacion ocupa el hueco
//    libre de la celda 2 si lo hay.
//  - Entre palabras hay un paso con las dos celdas vacias.
struct PasoBraille {
    uint8_t celda[2] = {0, 0};
    std::string letra[2];      // lo que se muestra debajo de cada celda
    std::string grupo;         // silaba (o numero / signo) a la que pertenece el paso
    bool inicio_grupo = false; // primer paso de esa silaba
    bool espacio = false;
};

namespace braille_lectura {

// Un caracter ya traducido (1 celda, o 2 si lleva prefijo)
struct Signo {
    uint8_t celda[2] = {0, 0};
    std::string letra[2];
    int n = 1;
    std::string texto;         // como se escribe (minuscula, para formar la silaba)
    std::string hablado;
    char clase = 'C';          // 'V' vocal, 'C' consonante, 'D' digito, 'P' puntuacion
    bool fuerte = false;       // vocal abierta (a e o) o vocal cerrada con tilde (i u con tilde)
};

static inline bool EsVocal(const std::string& t) {
    static const char* const v[] = {"a", "e", "i", "o", "u", "\xC3\xA1", "\xC3\xA9", "\xC3\xAD",
                                    "\xC3\xB3", "\xC3\xBA", "\xC3\xBC"};
    for (auto s : v) if (t == s) return true;
    return false;
}
static inline bool EsFuerte(const std::string& t) {   // a e o, con o sin tilde, y la i/u con tilde
    static const char* const v[] = {"a", "e", "o", "\xC3\xA1", "\xC3\xA9", "\xC3\xB3",
                                    "\xC3\xAD", "\xC3\xBA"};
    for (auto s : v) if (t == s) return true;
    return false;
}

// Grupos consonanticos que no se separan (van juntos al comienzo de la silaba)
static inline bool Inseparable(const std::string& a, const std::string& b) {
    if (b != "l" && b != "r") return false;
    static const char* const c[] = {"b", "c", "f", "g", "k", "p", "t", "d"};
    for (auto s : c) if (a == s) return !(a == "d" && b == "l");   // "dl" se separa
    return false;
}

// Divide una palabra (solo letras) en silabas. Devuelve el indice de signo donde
// empieza cada silaba. Los digrafos ch, ll, rr cuentan como una consonante.
static inline std::vector<size_t> Silabas(const std::vector<Signo>& s) {
    size_t n = s.size();
    // Unidades: indice del primer signo de cada letra o digrafo
    std::vector<size_t> u;
    std::vector<char> tipo;     // 'V' o 'C'
    for (size_t i = 0; i < n; i++) {
        const std::string& t = s[i].texto;
        bool vocal = EsVocal(t);
        if (t == "y") {   // la y es vocal al final de palabra o antes de consonante
            vocal = (i + 1 == n) || !EsVocal(s[i + 1].texto);
            if (i == 0) vocal = (n == 1);
        }
        u.push_back(i);
        tipo.push_back(vocal ? 'V' : 'C');
        if (!vocal && i + 1 < n) {
            const std::string& t2 = s[i + 1].texto;
            if ((t == "c" && t2 == "h") || (t == "l" && t2 == "l") || (t == "r" && t2 == "r")) i++;
        }
    }
    auto texto_u = [&](size_t k) { return s[u[k]].texto; };
    std::vector<size_t> cortes{0};
    size_t k = 0, m = u.size();
    while (k < m && tipo[k] == 'C') k++;            // consonantes iniciales
    while (k < m) {
        // nucleo vocalico desde k
        size_t f = k + 1;
        while (f < m && tipo[f] == 'V') {
            // hiato: dos vocales fuertes seguidas
            if (EsFuerte(texto_u(f - 1)) && EsFuerte(texto_u(f))) break;
            f++;
        }
        if (f >= m) break;
        if (tipo[f] == 'V') {                       // hiato: corte entre las vocales
            cortes.push_back(u[f]);
            k = f;
            continue;
        }
        size_t c = f;
        while (c < m && tipo[c] == 'C') c++;
        if (c >= m) break;                          // consonantes finales: quedan en la ultima silaba
        size_t nc = c - f, corte;
        if (nc == 1) corte = f;
        else if (nc == 2) corte = Inseparable(texto_u(f), texto_u(f + 1)) ? f : f + 1;
        else if (nc == 3) corte = Inseparable(texto_u(f + 1), texto_u(f + 2)) ? f + 1 : f + 2;
        else corte = f + 2;
        cortes.push_back(u[corte]);
        k = c;
    }
    return cortes;
}

static inline bool BuscarSigno(const std::string& texto, size_t& i, bool& numero, Signo& out) {
    unsigned char c = (unsigned char)texto[i];
    if (c >= '0' && c <= '9') {
        int idx = (c == '0') ? 9 : (c - '1');
        uint8_t pat = kSignosBraille[idx].puntos;
        if (!numero) {
            out.celda[0] = kPrefijoNumero; out.letra[0] = "#";
            out.celda[1] = pat; out.letra[1] = std::string(1, (char)c);
            out.n = 2;
            numero = true;
        } else {
            out.celda[0] = pat; out.letra[0] = std::string(1, (char)c);
        }
        out.texto = std::string(1, (char)c);
        out.hablado = kDigitosHablados[idx];
        out.clase = 'D';
        i++;
        return true;
    }
    // Signos de apertura del espanol: mismo signo que el de cierre
    if (texto.compare(i, 2, "\xC2\xBF") == 0) { i += 2; c = '?'; }
    else if (texto.compare(i, 2, "\xC2\xA1") == 0) { i += 2; c = '!'; }
    else c = 0;
    for (const auto& s : kSignosBraille) {
        size_t lmin = strlen(s.minuscula), lmay = strlen(s.mayuscula);
        bool es_min, es_may = false;
        if (c != 0) es_min = (s.minuscula[0] == (char)c && lmin == 1);
        else {
            es_min = texto.compare(i, lmin, s.minuscula) == 0;
            es_may = !es_min && s.tipo == kLetra && texto.compare(i, lmay, s.mayuscula) == 0;
        }
        if (!es_min && !es_may) continue;
        if (c == 0) i += es_min ? lmin : lmay;
        // Punto y coma dentro de un numero no lo terminan
        if (!(numero && (s.puntos == BR(0,0,1,0,0,0) || s.puntos == BR(0,1,0,0,0,0)))) numero = false;
        if (es_may) {
            out.celda[0] = kPrefijoMayuscula; out.letra[0] = "^";
            out.celda[1] = s.puntos; out.letra[1] = s.mayuscula;
            out.n = 2;
        } else {
            out.celda[0] = s.puntos; out.letra[0] = s.minuscula;
        }
        out.texto = s.minuscula;
        out.hablado = s.hablado;
        out.clase = s.tipo == kPuntuacion ? 'P' : (EsVocal(s.minuscula) ? 'V' : 'C');
        return true;
    }
    return false;
}

}  // namespace braille_lectura

// voz (opcional): silabas separadas por guion y palabras por barra,
// p. ej. "Tengo 25 años." -> "ten - go / 25 / a - ños."
static inline std::vector<PasoBraille> CodificarTexto(const std::string& texto, std::string* voz = nullptr) {
    using namespace braille_lectura;
    std::vector<PasoBraille> pasos;
    std::vector<std::vector<Signo>> palabras(1);
    bool numero = false;
    size_t i = 0;
    while (i < texto.size()) {
        unsigned char c = (unsigned char)texto[i];
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
            i++;
            numero = false;
            if (!palabras.back().empty()) palabras.emplace_back();
            continue;
        }
        Signo s;
        if (BuscarSigno(texto, i, numero, s)) {
            palabras.back().push_back(s);
        } else if (i < texto.size() && (unsigned char)texto[i] == c) {
            // Caracter sin representacion: se salta completo (todos sus bytes UTF-8)
            i++;
            while (i < texto.size() && ((unsigned char)texto[i] & 0xC0) == 0x80) i++;
        }
    }
    if (palabras.back().empty()) palabras.pop_back();

    for (size_t w = 0; w < palabras.size(); w++) {
        const std::vector<Signo>& pal = palabras[w];
        if (w > 0) { PasoBraille e; e.espacio = true; pasos.push_back(e); }
        // Grupos: silabas de cada tramo de letras, numeros de dos en dos, signos sueltos
        std::vector<std::pair<size_t, size_t>> grupos;   // [inicio, fin)
        size_t a = 0;
        while (a < pal.size()) {
            size_t b = a;
            char cl = pal[a].clase;
            bool letras = (cl == 'V' || cl == 'C');
            while (b < pal.size() && (letras ? (pal[b].clase == 'V' || pal[b].clase == 'C')
                                             : pal[b].clase == cl)) b++;
            if (letras) {
                std::vector<Signo> tramo(pal.begin() + a, pal.begin() + b);
                std::vector<size_t> cortes = Silabas(tramo);
                for (size_t k = 0; k < cortes.size(); k++) {
                    size_t fin = (k + 1 < cortes.size()) ? cortes[k + 1] : tramo.size();
                    grupos.push_back({a + cortes[k], a + fin});
                }
            } else if (cl == 'D') {
                grupos.push_back({a, b});                 // el numero completo
            } else {
                for (size_t k = a; k < b; k++) grupos.push_back({k, k + 1});
            }
            a = b;
        }
        // Empacar cada grupo en pasos de dos celdas
        std::string voz_palabra;
        bool pegar_numero = false;
        for (const auto& g : grupos) {
            std::string nombre;
            for (size_t k = g.first; k < g.second; k++) nombre += pal[k].texto;
            char cl = pal[g.first].clase;
            if (cl == 'P') {
                // en la voz solo se conserva la coma o el punto decimal de un numero
                if (!voz_palabra.empty() && (nombre == "," || nombre == ".") &&
                    voz_palabra.back() >= '0' && voz_palabra.back() <= '9' &&
                    &g != &grupos.back() && pal[(&g + 1)->first].clase == 'D') {
                    voz_palabra += nombre;
                    pegar_numero = true;
                }
                // ocupa la celda 2 libre del paso anterior, si la hay
                if (!pasos.empty() && !pasos.back().espacio && pasos.back().letra[1].empty() &&
                    !pasos.back().letra[0].empty()) {
                    PasoBraille& p = pasos.back();
                    p.celda[1] = pal[g.first].celda[0]; p.letra[1] = pal[g.first].letra[0];
                    continue;
                }
            } else {
                if (!voz_palabra.empty() && !pegar_numero) voz_palabra += " - ";
                voz_palabra += nombre;
                pegar_numero = false;
            }
            int libre = 0;            // celdas libres en el paso actual
            bool primero = true;
            for (size_t k = g.first; k < g.second; k++) {
                const Signo& s = pal[k];
                if (libre < s.n) {    // el prefijo nunca queda solo en la celda 2
                    PasoBraille p;
                    p.grupo = nombre;
                    p.inicio_grupo = primero;
                    primero = false;
                    pasos.push_back(p);
                    libre = 2;
                }
                PasoBraille& p = pasos.back();
                int pos = 2 - libre;
                for (int j = 0; j < s.n; j++) {
                    p.celda[pos + j] = s.celda[j];
                    p.letra[pos + j] = s.letra[j];
                }
                libre -= s.n;
            }
        }
        if (voz && !voz_palabra.empty()) {
            if (!voz->empty()) *voz += " / ";
            *voz += voz_palabra;
        }
    }
    return pasos;
}

#undef BR
#endif // _BRAILLE_ES_H_
