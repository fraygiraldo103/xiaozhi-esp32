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
// Cada paso muestra un caracter en las dos celdas de lectura:
//  - letra o signo normal: celda 1 = caracter, celda 2 vacia
//  - mayuscula: celda 1 = prefijo de mayuscula, celda 2 = letra
//  - primer digito de un numero: celda 1 = prefijo de numero, celda 2 = digito
//  - espacio: las dos celdas vacias
struct PasoBraille {
    uint8_t celda[2] = {0, 0};
    std::string letra[2];      // lo que se muestra debajo de cada celda
    std::string hablado;       // como se deletrea en voz alta ("" en los espacios)
    bool espacio = false;
};

static inline std::vector<PasoBraille> CodificarTexto(const std::string& texto) {
    std::vector<PasoBraille> pasos;
    bool numero = false;
    size_t i = 0;
    while (i < texto.size()) {
        unsigned char c = (unsigned char)texto[i];
        PasoBraille p;
        // Espacios y saltos de linea
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
            i++;
            numero = false;
            if (!pasos.empty() && pasos.back().espacio) continue;   // un solo espacio seguido
            p.espacio = true;
            pasos.push_back(p);
            continue;
        }
        // Digitos
        if (c >= '0' && c <= '9') {
            int idx = (c == '0') ? 9 : (c - '1');
            uint8_t pat = kSignosBraille[idx].puntos;
            if (!numero) {
                p.celda[0] = kPrefijoNumero; p.letra[0] = "#";
                p.celda[1] = pat; p.letra[1] = std::string(1, (char)c);
                numero = true;
            } else {
                p.celda[0] = pat; p.letra[0] = std::string(1, (char)c);
            }
            p.hablado = kDigitosHablados[idx];
            pasos.push_back(p);
            i++;
            continue;
        }
        // Signos de apertura del espanol: mismo signo que el de cierre
        if (texto.compare(i, 2, "\xC2\xBF") == 0) { i += 2; c = '?'; }
        else if (texto.compare(i, 2, "\xC2\xA1") == 0) { i += 2; c = '!'; }
        else c = 0;
        bool hallado = false;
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
            if (!(numero && (s.puntos == BR(0,0,1,0,0,0) || s.puntos == BR(0,1,0,0,0,0)))) {
                numero = false;
            }
            if (es_may) {
                p.celda[0] = kPrefijoMayuscula; p.letra[0] = "^";
                p.celda[1] = s.puntos; p.letra[1] = s.mayuscula;
                p.hablado = std::string(s.hablado) + " mayuscula";
            } else {
                p.celda[0] = s.puntos; p.letra[0] = s.minuscula;
                p.hablado = s.hablado;
            }
            pasos.push_back(p);
            hallado = true;
            break;
        }
        if (!hallado && c == 0) {
            // Caracter sin representacion: se salta completo (todos sus bytes UTF-8)
            i++;
            while (i < texto.size() && ((unsigned char)texto[i] & 0xC0) == 0x80) i++;
        }
    }
    while (!pasos.empty() && pasos.back().espacio) pasos.pop_back();
    return pasos;
}

#undef BR
#endif // _BRAILLE_ES_H_
