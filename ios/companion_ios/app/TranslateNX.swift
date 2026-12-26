import Bridge
import SwiftUI
import Translation
import UIKit

@main
struct TranslateNXApp: SwiftUI.App {
    private let translator = AppleTranslator()

    var body: some Scene {
        WindowGroup {
            Screen(translator: translator)
                .ignoresSafeArea()
                .background(Sessions(translator: translator))
                .preferredColorScheme(.dark)
                .statusBarHidden(false)
        }
    }
}

/// Bütün uygulama Kotlin tarafında (src/iosMain/kotlin/Main.kt)
struct Screen: UIViewControllerRepresentable {
    let translator: AppleTranslator

    func makeUIViewController(context: Context) -> UIViewController {
        MainKt.mainController(translator: translator)
    }

    func updateUIViewController(_ controller: UIViewController, context: Context) {}
}

/// Apple'ın çevrimdışı çevirisi yalnızca Swift'ten kullanılabiliyor ve oturumu bir SwiftUI görünümünden alıyor.
final class AppleTranslator: NSObject, NativeTranslator {
    let queue = TranslationQueue()

    func languages() -> Int32 {
        guard #available(iOS 18.0, *) else { return 0 }
        return queue.count
    }

    func status(src: String, dst: String, reply: Reply) {
        guard #available(iOS 18.0, *) else { return reply.send(lines: ["0"]) }
        Task {
            let found = await LanguageAvailability().status(from: Locale.Language(identifier: src), to: Locale.Language(identifier: dst))
            reply.send(lines: [found == .installed ? "2" : found == .supported ? "1" : "0"])
        }
    }

    func translate(lines: [String], src: String, dst: String, reply: Reply) {
        submit(Job(lines: lines, src: src, dst: dst, reply: reply))
    }

    /// Boş iş: iOS dil paketini kendi penceresiyle sorup indirir
    func install(src: String, dst: String, reply: Reply) {
        submit(Job(lines: [], src: src, dst: dst, reply: reply))
    }

    private func submit(_ job: Job) {
        Task { @MainActor in queue.add(job) }
    }
}

struct Job {
    let lines: [String]
    let src: String
    let dst: String
    let reply: Reply
}

/// Aynı dil çiftinin işleri tek oturumda sırayla yapılır; çift değişince yeni oturum istenir.
final class TranslationQueue: ObservableObject {
    struct Pair: Equatable {
        var src = ""
        var dst = ""
        var round = 0
    }

    @Published private(set) var pair = Pair()
    private(set) var count: Int32 = 20
    private var jobs: AsyncStream<Job>?
    private var input: AsyncStream<Job>.Continuation?

    init() {
        if #available(iOS 18.0, *) {
            Task { @MainActor in
                let all = await LanguageAvailability().supportedLanguages
                count = Int32(Set(all.compactMap { $0.languageCode?.identifier }).count)
            }
        }
    }

    @MainActor
    func add(_ job: Job) {
        if input == nil || job.src != pair.src || job.dst != pair.dst {
            input?.finish()
            let stream = AsyncStream<Job>.makeStream()
            jobs = stream.stream
            input = stream.continuation
            pair = Pair(src: job.src, dst: job.dst, round: pair.round + 1)
        }
        input?.yield(job)
    }

    @available(iOS 18.0, *)
    @MainActor
    func run(_ session: TranslationSession) async {
        guard let jobs else { return }
        self.jobs = nil
        let round = pair.round
        for await job in jobs {
            do {
                if job.lines.isEmpty {
                    try await session.prepareTranslation()
                    job.reply.send(lines: [])
                } else {
                    let out = try await session.translations(from: job.lines.map { TranslationSession.Request(sourceText: $0) })
                    job.reply.send(lines: out.map(\.targetText))
                }
            } catch {
                job.reply.send(lines: nil)
                break
            }
        }
        // Oturum bitti ya da bozuldu: sonraki iş yenisini ister
        if round == pair.round { input = nil }
    }
}

struct Sessions: View {
    let translator: AppleTranslator

    var body: some View {
        if #available(iOS 18.0, *) {
            SessionView(queue: translator.queue)
        } else {
            Color.clear
        }
    }
}

@available(iOS 18.0, *)
private struct SessionView: View {
    @ObservedObject var queue: TranslationQueue

    var body: some View {
        // Kimlik değişince görünüm yenilenir; aynı çift için bile yeni oturum gelir
        Color.clear
            .translationTask(queue.pair.round == 0 ? nil : TranslationSession.Configuration(
                source: Locale.Language(identifier: queue.pair.src), target: Locale.Language(identifier: queue.pair.dst)
            )) { session in
                await queue.run(session)
            }
            .id(queue.pair.round)
    }
}
