import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;

/** 102 hedef dilin adını her arayüz dilinde Unicode CLDR'den alır: java tools/LangNames.java > (i18n/names.json yazılır) */
public class LangNames {
    public static void main(String[] a) throws Exception {
        String src = Files.readString(Path.of("overlay/include/i18n.hpp"), StandardCharsets.UTF_8);
        List<String> targets = grab(src, "kTargets\\[\\] = \\{(.*?)\\};");
        String ovl = Files.readString(Path.of("overlay/source/main.cpp"), StandardCharsets.UTF_8);
        Map<String, String> own = Map.of("IW", "he", "JW", "jv", "NO", "nb");
        List<String> uis = new ArrayList<>();
        Matcher m = Pattern.compile("\\{\"([A-Z-]+)\", \"[^\"]+\"\\}").matcher(src);
        while (m.find()) uis.add(m.group(1).toLowerCase(Locale.ROOT));
        StringBuilder out = new StringBuilder("{\n");
        for (int i = 0; i < uis.size(); i++) {
            String ui = uis.get(i);
            Locale loc = Locale.forLanguageTag(Map.of("zh-tw", "zh-Hant-TW", "no", "nb", "tl", "fil").getOrDefault(ui, ui));
            out.append('"').append(ui).append("\": {");
            for (int j = 0; j < targets.size(); j++) {
                String t = targets.get(j), name;
                Matcher n = Pattern.compile("code == \"" + t + "\"\\) return L\\(\"([^\"]+)\", \"([^\"]+)\"\\)").matcher(ovl);
                if (!n.find()) throw new IllegalStateException(t);
                if (ui.equals("en")) name = n.group(2);
                else if (ui.equals("tr")) name = n.group(1);
                else {
                    name = Locale.forLanguageTag(own.getOrDefault(t, t.toLowerCase(Locale.ROOT))).getDisplayLanguage(loc);
                    if (t.equals("NO")) name = Locale.forLanguageTag("no").getDisplayLanguage(loc);
                    if (name.equalsIgnoreCase(t) || name.isEmpty()) name = n.group(2);
                    name = name.substring(0, 1).toUpperCase(loc) + name.substring(1);
                }
                out.append(j > 0 ? ", " : "").append('"').append(t.toLowerCase(Locale.ROOT)).append("\": \"").append(name).append('"');
            }
            out.append(i + 1 < uis.size() ? "},\n" : "}\n");
        }
        Files.writeString(Path.of("i18n/names.json"), out.append("}\n"), StandardCharsets.UTF_8);
    }

    static List<String> grab(String s, String re) {
        Matcher m = Pattern.compile(re, Pattern.DOTALL).matcher(s);
        if (!m.find()) throw new IllegalStateException(re);
        List<String> out = new ArrayList<>();
        Matcher q = Pattern.compile("\"([^\"]+)\"").matcher(m.group(1));
        while (q.find()) out.add(q.group(1));
        return out;
    }
}
