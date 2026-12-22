// Copyright (c) 2026 Alexander Shprenger <alexander@shprenger.com>

// Offline test of the text of the SMTP messages: every message is made with a fixed date and fixed boundaries and
// compared with its "golden" file in tests/golden/smtp. tests/tools/check_golden_messages.py reads the same files with
// the parser of Python, the other side of the format.
//
//   smtp_render_test DIR            - compares
//   smtp_render_test DIR --update   - writes the files anew (look at the difference before the commit)

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <ashprenger/mail/message/message.h>
#include "access.h"
#include "render.h"

using namespace ashprenger::mail;

namespace {
    smtp::message base() {
        smtp::message m;
        m.from("sender@example.com", "Sender").to("anna@example.com", "Anna").message_id("<fixed@example.com>");
        return m;
    }

    struct sample {
        std::string name;
        std::function<smtp::message()> make;
        smtp::detail::render_options options {};
    };

    std::vector<sample> samples(const std::string& dir) {
        const auto file = dir + "/attached.txt";
        std::ofstream(file, std::ios::binary) << "the content of the file\n";
        std::string binary;
        for (int i = 0; i < 300; ++i) binary.push_back(static_cast<char>(i % 256));

        return {
            {"ascii", [] { return base().subject("Hello").text("Hello!\nThe second line.\n.A point at the beginning."); }},
            {"national-qp", [] { return base().subject("Привет").text("Mostly ASCII text with a word: café. And more English words, so that the text is long.\nСтрока"); }},
            {"national-base64", [] { return base().subject("Тема письма").text("Это письмо полностью на русском языке, поэтому Base64 короче."); }},
            {"national-8bit", [] { return base().subject("Тема").text("Текст на русском."); }, {.eight_bit = true}},
            {"html-alternative", [] { return base().subject("Both").text("Plain").html("<p>Html</p>"); }},
            {"inline-related", [binary] {
                return base().subject("Inline").text("Plain").html("<img src=\"cid:pic\">").attach_inline("pic", "pic.png", "image/png", binary);
            }},
            {"attachments", [binary, file] {
                return base().subject("Files").text("See the files.").attach("отчёт.pdf", "application/pdf", binary)
                    .attach("a \"quoted\" name.bin", "application/octet-stream", "x").attach_file(file);
            }},
            {"long-lines", [] {
                return base().subject(std::string("A very long subject that has many words in it so that the header must be folded at the spaces"))
                    .header("X-Long", std::string(30, 'a') + " " + std::string(30, 'b') + " " + std::string(30, 'c'))
                    .text(std::string(1200, 'x') + "\nshort");
            }},
            {"utf8-addresses", [] {
                smtp::message m;
                m.from("sender@пример.рф", "Отправитель").to("anna@пример.рф").message_id("<fixed@example.com>").subject("IDN").text("x");
                return m;
            }},
            {"utf8-addresses-smtputf8", [] {
                smtp::message m;
                m.from("отправитель@пример.рф", "Отправитель").to("anna@пример.рф").message_id("<fixed@example.com>").subject("IDN").text("x");
                return m;
            }, {.eight_bit = true, .utf8 = true}},
            {"headers", [] {
                return base().cc("bob@example.com", "Bob, Jr.").reply_to("reply@example.com").subject("Headers").priority(smtp::priority::high)
                    .read_receipt().header("List-Unsubscribe", "<mailto:off@example.com>").text("x");
            }},
        };
    }

    std::string read(const std::string& path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
}

int main(const int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: smtp_render_test DIR [--update]\n";
        return 2;
    }
    const std::string dir = argv[1];
    const bool update = argc > 2 && std::string(argv[2]) == "--update";
    int failed = 0;
    for (auto& one : samples(dir)) {
        auto options = one.options;
        options.date = "Fri, 11 Dec 2026 12:00:00 +0000";
        options.fixed_boundaries = true;
        const auto mail = one.make();
        if (!mail.valid()) {
            std::cout << "WRONG " << one.name << ": " << mail.problem() << "\n";
            ++failed;
            continue;
        }
        const auto rendered = smtp::detail::access::render(mail, options);
        std::string problem;
        const auto text = smtp::detail::whole_text(rendered, problem);
        if (!text || text->size() != rendered.size) {
            std::cout << "WRONG " << one.name << ": " << (problem.empty() ? "the size is wrong" : problem) << "\n";
            ++failed;
            continue;
        }
        const auto path = dir + "/" + one.name + ".eml";
        if (update) {
            std::ofstream(path, std::ios::binary) << *text;
            std::cout << "wrote " << path << "\n";
        } else if (read(path) != *text) {
            std::cout << "WRONG " << one.name << ": differs from " << path << "\n";
            ++failed;
        } else
            std::cout << "OK    " << one.name << "\n";
    }
    std::cout << (failed ? std::to_string(failed) + " failed" : std::string("all right")) << "\n";
    return failed ? 1 : 0;
}
