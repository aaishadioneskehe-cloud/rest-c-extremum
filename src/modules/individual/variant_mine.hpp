#pragma once
// ============================================================================
// ИНДИВИДУАЛЬНЫЙ ВАРИАНТ: Алгоритм поиска экстремальных значений
// в числовых массивах (прямая и обратная задачи).
//
// Студент: Ефимов Максим Юрьевич, гр. УИБО-11-25 (РТУ МИРЭА, каф. ИТГУ).
// Зависимости: только стандартная библиотека C++17 и ../../json.hpp.
// Namespace: TaskVariant (требование каркаса task.hpp).
// ============================================================================

#include <cmath>
#include <cctype>
#include <string>
#include <vector>
#include "../../json.hpp"

namespace TaskVariant {

    // Константы из постановки курсовой работы
    inline constexpr int    MAX_SIZE = 100;       // наибольший размер массива
    inline constexpr double EPS      = 0.000001;  // допуск при сравнении вещественных чисел (1e-6)

    // ------------------------------------------------------------------------
    // Структура входных данных. Соответствует полям JSON-запроса:
    //   { "data": [12, -7, 45, 3.5, 45], "desired_range": 20 }
    // ------------------------------------------------------------------------
    struct Input {
        std::vector<double> data;           // одномерный массив вещественных чисел (1..100)
        double              desired_range = 0.0; // желаемый размах (не меньше 0)

        // Служебные флаги парсера для строгой валидации неполных/невалидных JSON
        bool        has_data          = false;
        bool        has_desired_range = false;
        std::string parse_error;
    };

    // ------------------------------------------------------------------------
    // Описание одного элемента, который нужно уменьшить в обратной задаче.
    // ------------------------------------------------------------------------
    struct Adjustment {
        int    index          = 0;   // порядковый номер элемента (1..n)
        double original_value = 0.0; // исходное значение элемента
        double decrease_by    = 0.0; // величина уменьшения (arr[i] - limit)
        double target_value   = 0.0; // наибольшее допустимое значение (limit)
    };

    // ------------------------------------------------------------------------
    // Структура выходных данных. Соответствует полям JSON-ответа.
    // ------------------------------------------------------------------------
    struct Output {
        // Прямая задача
        int    count     = 0;        // количество элементов массива
        double max_value = 0.0;      // максимальный элемент M
        int    max_index = 0;        // номер первого максимума (1..n)
        double min_value = 0.0;      // минимальный элемент m
        int    min_index = 0;        // номер первого минимума (1..n)
        double range     = 0.0;      // размах массива R = M - m

        // Обратная задача
        double                  desired_range     = 0.0;   // заданный размах D
        double                  limit             = 0.0;   // допустимый порог L = m + D
        bool                    already_satisfied = false; // true, если изменений не требуется
        int                     change_count      = 0;     // число изменяемых элементов
        std::vector<Adjustment> adjustments;               // список элементов для уменьшения
    };

    // ------------------------------------------------------------------------
    // Вспомогательные функции из курсовой работы: поиск индексов экстремумов.
    // При повторении экстремума возвращается индекс первого такого элемента
    // (строгие сравнения '>' и '<').
    // ------------------------------------------------------------------------
    inline int findMax(const std::vector<double>& arr) {
        int maxIndex = 0;
        for (int i = 1; i < static_cast<int>(arr.size()); ++i) {
            if (arr[i] > arr[maxIndex]) {
                maxIndex = i;
            }
        }
        return maxIndex;
    }

    inline int findMin(const std::vector<double>& arr) {
        int minIndex = 0;
        for (int i = 1; i < static_cast<int>(arr.size()); ++i) {
            if (arr[i] < arr[minIndex]) {
                minIndex = i;
            }
        }
        return minIndex;
    }

    // ------------------------------------------------------------------------
    // Внутренние утилиты строгого разбора JSON (без сторонних библиотек).
    // ------------------------------------------------------------------------
    namespace detail {

        inline void skip_ws(const std::string& s, size_t& pos) {
            while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
                ++pos;
            }
        }

        inline bool parse_json_string(const std::string& s, size_t& pos, std::string& out) {
            if (pos >= s.size() || s[pos] != '"') return false;
            ++pos;
            out.clear();
            while (pos < s.size()) {
                char c = s[pos++];
                if (c == '"') return true;
                if (c == '\\') {
                    if (pos >= s.size()) return false;
                    char esc = s[pos++];
                    switch (esc) {
                        case '"':  out += '"';  break;
                        case '\\': out += '\\'; break;
                        case '/':  out += '/';  break;
                        case 'b':  out += '\b'; break;
                        case 'f':  out += '\f'; break;
                        case 'n':  out += '\n'; break;
                        case 'r':  out += '\r'; break;
                        case 't':  out += '\t'; break;
                        default:   out += esc;  break;
                    }
                } else {
                    out += c;
                }
            }
            return false;
        }

        // Строгий разбор JSON-числа по RFC 8259 (без "5abc", "NaN", "Infinity").
        inline bool parse_json_number(const std::string& s, size_t& pos, double& out) {
            size_t start = pos;
            if (pos < s.size() && s[pos] == '-') ++pos;
            if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos]))) {
                return false;
            }
            if (s[pos] == '0') {
                ++pos;
                if (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    return false; // ведущие нули запрещены в JSON
                }
            } else {
                while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    ++pos;
                }
            }
            if (pos < s.size() && s[pos] == '.') {
                ++pos;
                if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    return false;
                }
                while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    ++pos;
                }
            }
            if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
                ++pos;
                if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    return false;
                }
                while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
                    ++pos;
                }
            }
            // После числа должен идти разделитель JSON, а не буквы/мусор
            if (pos < s.size()) {
                char next = s[pos];
                if (!std::isspace(static_cast<unsigned char>(next)) &&
                    next != ',' && next != ']' && next != '}') {
                    return false;
                }
            }
            try {
                std::string token = s.substr(start, pos - start);
                size_t idx = 0;
                double val = std::stod(token, &idx);
                if (idx != token.size() || !std::isfinite(val)) return false;
                out = val;
                return true;
            } catch (...) {
                return false;
            }
        }

        // Пропуск произвольного JSON-значения для неизвестных дополнительных полей.
        inline bool skip_json_value(const std::string& s, size_t& pos, int depth = 0) {
            if (depth > 16) return false;
            skip_ws(s, pos);
            if (pos >= s.size()) return false;
            char c = s[pos];
            if (c == '"') {
                std::string dummy;
                return parse_json_string(s, pos, dummy);
            }
            if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
                double dummy = 0.0;
                return parse_json_number(s, pos, dummy);
            }
            if (s.compare(pos, 4, "true") == 0)  { pos += 4; return true; }
            if (s.compare(pos, 5, "false") == 0) { pos += 5; return true; }
            if (s.compare(pos, 4, "null") == 0)  { pos += 4; return true; }
            if (c == '[') {
                ++pos;
                skip_ws(s, pos);
                if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
                while (pos < s.size()) {
                    if (!skip_json_value(s, pos, depth + 1)) return false;
                    skip_ws(s, pos);
                    if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                    if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
                    return false;
                }
                return false;
            }
            if (c == '{') {
                ++pos;
                skip_ws(s, pos);
                if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
                while (pos < s.size()) {
                    skip_ws(s, pos);
                    std::string k;
                    if (!parse_json_string(s, pos, k)) return false;
                    skip_ws(s, pos);
                    if (pos >= s.size() || s[pos] != ':') return false;
                    ++pos;
                    if (!skip_json_value(s, pos, depth + 1)) return false;
                    skip_ws(s, pos);
                    if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                    if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
                    return false;
                }
                return false;
            }
            return false;
        }

        inline double clean_zero(double v) {
            return (std::fabs(v) < 1e-12) ? 0.0 : v;
        }

    } // namespace detail

    // ------------------------------------------------------------------------
    // Разбор JSON-тела запроса в Input.
    // Ожидается объект: { "data": [ ... ], "desired_range": <число> }
    // ------------------------------------------------------------------------
    inline Input parse(const std::string& body) {
        Input in{};
        size_t pos = 0;
        detail::skip_ws(body, pos);
        if (pos >= body.size() || body[pos] != '{') {
            in.parse_error = "Invalid JSON: expected object starting with '{'";
            return in;
        }
        ++pos;
        detail::skip_ws(body, pos);

        // Пустой объект "{}" — валидный JSON, но без обязательных полей
        if (pos < body.size() && body[pos] == '}') {
            ++pos;
            detail::skip_ws(body, pos);
            if (pos != body.size()) {
                in.parse_error = "Invalid JSON: unexpected trailing characters";
            }
            return in;
        }

        while (pos < body.size()) {
            detail::skip_ws(body, pos);
            std::string key;
            if (!detail::parse_json_string(body, pos, key)) {
                in.parse_error = "Invalid JSON: expected string key";
                return in;
            }
            detail::skip_ws(body, pos);
            if (pos >= body.size() || body[pos] != ':') {
                in.parse_error = "Invalid JSON: expected ':' after key";
                return in;
            }
            ++pos;
            detail::skip_ws(body, pos);

            if (key == "data") {
                if (in.has_data) {
                    in.parse_error = "Duplicate field: data";
                    return in;
                }
                in.has_data = true;
                if (pos >= body.size() || body[pos] != '[') {
                    in.parse_error = "Field 'data' must be a JSON array of numbers";
                    return in;
                }
                ++pos;
                detail::skip_ws(body, pos);
                if (pos < body.size() && body[pos] == ']') {
                    ++pos; // пустой массив — обработается в validate()
                } else {
                    while (pos < body.size()) {
                        detail::skip_ws(body, pos);
                        double elem = 0.0;
                        if (!detail::parse_json_number(body, pos, elem)) {
                            in.parse_error = "Field 'data' contains a non-numeric or invalid element";
                            return in;
                        }
                        in.data.push_back(elem);
                        detail::skip_ws(body, pos);
                        if (pos < body.size() && body[pos] == ',') {
                            ++pos;
                            continue;
                        }
                        if (pos < body.size() && body[pos] == ']') {
                            ++pos;
                            break;
                        }
                        in.parse_error = "Invalid JSON: expected ',' or ']' in 'data' array";
                        return in;
                    }
                }
            } else if (key == "desired_range") {
                if (in.has_desired_range) {
                    in.parse_error = "Duplicate field: desired_range";
                    return in;
                }
                in.has_desired_range = true;
                double val = 0.0;
                if (!detail::parse_json_number(body, pos, val)) {
                    in.parse_error = "Field 'desired_range' must be a valid number";
                    return in;
                }
                in.desired_range = val;
            } else {
                if (!detail::skip_json_value(body, pos)) {
                    in.parse_error = "Invalid JSON value for field '" + key + "'";
                    return in;
                }
            }

            detail::skip_ws(body, pos);
            if (pos < body.size() && body[pos] == ',') {
                ++pos;
                detail::skip_ws(body, pos);
                if (pos >= body.size() || body[pos] == '}') {
                    in.parse_error = "Invalid JSON: trailing comma";
                    return in;
                }
                continue;
            }
            if (pos < body.size() && body[pos] == '}') {
                ++pos;
                detail::skip_ws(body, pos);
                if (pos != body.size()) {
                    in.parse_error = "Invalid JSON: unexpected trailing characters";
                }
                return in;
            }
            in.parse_error = "Invalid JSON: expected ',' or '}'";
            return in;
        }

        in.parse_error = "Invalid JSON: unexpected end of input";
        return in;
    }

    // ------------------------------------------------------------------------
    // Проверка входных данных до вычислений.
    // Возвращает "" если всё корректно, иначе — описание ошибки (HTTP 400).
    // ------------------------------------------------------------------------
    inline std::string validate(const Input& in) {
        if (!in.parse_error.empty()) {
            return in.parse_error;
        }
        if (!in.has_data) {
            return "Missing required field: data";
        }
        if (!in.has_desired_range) {
            return "Missing required field: desired_range";
        }
        if (in.data.empty()) {
            return "Array 'data' must contain at least 1 element";
        }
        if (static_cast<int>(in.data.size()) > MAX_SIZE) {
            return "Array 'data' size must not exceed " + std::to_string(MAX_SIZE);
        }
        for (size_t i = 0; i < in.data.size(); ++i) {
            if (!std::isfinite(in.data[i])) {
                return "Array 'data' contains non-finite value at index " + std::to_string(i + 1);
            }
        }
        if (!std::isfinite(in.desired_range) || in.desired_range < 0.0) {
            return "desired_range must be >= 0";
        }
        return "";
    }

    // ------------------------------------------------------------------------
    // Основной расчёт: прямая и обратная задачи поиска экстремумов.
    // ------------------------------------------------------------------------
    inline Output calculate(const Input& in) {
        Output out{};
        const int n = static_cast<int>(in.data.size());
        const int maxIndex = findMax(in.data);
        const int minIndex = findMin(in.data);

        // Прямая задача: формулы (1.1), (1.2), (1.3)
        out.count     = n;
        out.max_value = detail::clean_zero(in.data[maxIndex]);
        out.max_index = maxIndex + 1;
        out.min_value = detail::clean_zero(in.data[minIndex]);
        out.min_index = minIndex + 1;
        out.range     = detail::clean_zero(in.data[maxIndex] - in.data[minIndex]);

        // Обратная задача: формулы (1.4), (1.5) с допуском EPS = 0.000001
        out.desired_range = detail::clean_zero(in.desired_range);
        const double raw_limit = in.data[minIndex] + in.desired_range;
        out.limit = detail::clean_zero(raw_limit);

        for (int i = 0; i < n; ++i) {
            if (in.data[i] > raw_limit + EPS) {
                Adjustment adj;
                adj.index          = i + 1;
                adj.original_value = detail::clean_zero(in.data[i]);
                adj.decrease_by    = detail::clean_zero(in.data[i] - raw_limit);
                adj.target_value   = out.limit;
                out.adjustments.push_back(adj);
            }
        }

        out.change_count      = static_cast<int>(out.adjustments.size());
        out.already_satisfied = (out.change_count == 0);
        return out;
    }

    // ------------------------------------------------------------------------
    // Формирование JSON-ответа из Output.
    // ------------------------------------------------------------------------
    inline std::string to_json(const Output& out) {
        JArr adj_arr;
        for (const auto& a : out.adjustments) {
            JObj item;
            item.int_("index", a.index);
            item.num("original_value", a.original_value);
            item.num("decrease_by", a.decrease_by);
            item.num("target_value", a.target_value);
            adj_arr.add(item.str());
        }

        JObj o;
        o.int_("count", out.count);
        o.num("max_value", out.max_value);
        o.int_("max_index", out.max_index);
        o.num("min_value", out.min_value);
        o.int_("min_index", out.min_index);
        o.num("range", out.range);
        o.num("desired_range", out.desired_range);
        o.num("limit", out.limit);
        o.raw("already_satisfied", out.already_satisfied ? "true" : "false");
        o.int_("change_count", out.change_count);
        o.raw("adjustments", adj_arr.str());
        return o.str();
    }

} // namespace TaskVariant
