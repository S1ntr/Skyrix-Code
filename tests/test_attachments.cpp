#include <QJsonArray>
#include <QPainter>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "app/AttachmentsController.h"
#include "app/SessionManager.h"
#include "core/Attachments.h"
#include "core/SessionStore.h"
#include "providers/ProviderCatalog.h"
#include "providers/google/Gemini.h"
#include "providers/openai/ChatCompletions.h"
#include "providers/openai/Responses.h"

using namespace skyrix;

namespace {

QImage picture(int w, int h, bool noisy = false)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(0x3b, 0x8b, 0xff));
    if (noisy) { // incompressible: PNG gets big, JPEG is needed
        QRandomGenerator rng(42);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                img.setPixel(x, y, rng.generate() | 0xff000000u);
    }
    return img;
}

void write(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

ChatRequest requestWithPicture()
{
    ChatRequest r;
    r.model = "m";
    r.messages = QJsonArray{QJsonObject{
        {"role", "user"},
        {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "what is this?"}},
                               QJsonObject{{"type", "image"},
                                           {"source", QJsonObject{{"type", "base64"},
                                                                  {"media_type", "image/png"},
                                                                  {"data", "AAAA"}}}}}}}};
    return r;
}

} // namespace

class TestAttachments : public QObject {
    Q_OBJECT

private slots:
    void smallPicturesAreCopiedAsTheyAre()
    {
        QTemporaryDir dir;
        const QString src = dir.filePath("in/shot.png");
        QDir().mkpath(dir.filePath("in"));
        QVERIFY(picture(200, 100).save(src));
        const Attachment a = prepareAttachment(src, dir.filePath("store"));
        QVERIFY2(a.error.isEmpty(), qPrintable(a.error));
        QCOMPARE(a.kind, QStringLiteral("image"));
        QCOMPARE(a.mediaType, QStringLiteral("image/png"));
        QCOMPARE(a.name, QStringLiteral("shot.png"));
        QCOMPARE(QSize(a.width, a.height), QSize(200, 100));
        QFile in(src), out(a.path);
        QVERIFY(in.open(QIODevice::ReadOnly) && out.open(QIODevice::ReadOnly));
        QCOMPARE(out.readAll(), in.readAll());
        QVERIFY(a.path.startsWith(dir.filePath("store")));
    }

    void bigPicturesAreScaled()
    {
        QTemporaryDir dir;
        const QString src = dir.filePath("big.png");
        QVERIFY(picture(4000, 1000).save(src));
        const Attachment a = prepareAttachment(src, dir.filePath("store"));
        QVERIFY(a.error.isEmpty());
        QCOMPARE(a.width, 1568);
        QCOMPARE(a.height, 392);
        QVERIFY(QImage(a.path).size() == QSize(1568, 392));
    }

    void heavyPicturesBecomeJpeg()
    {
        QTemporaryDir dir;
        AttachmentLimits limits;
        limits.maxImageBytes = 200 * 1024;
        const Attachment a =
            prepareImage(picture(1200, 900, true), "photo.png", dir.path(), limits);
        QVERIFY(a.error.isEmpty());
        QCOMPARE(a.mediaType, QStringLiteral("image/jpeg"));
        QVERIFY(a.bytes <= limits.maxImageBytes);
        QVERIFY(QFileInfo(a.path).suffix() == QLatin1String("jpg"));
    }

    void textFilesAndRefusals()
    {
        QTemporaryDir dir;
        write(dir.filePath("notes.md"), "# Notes\nčeština ok\n");
        const Attachment t = prepareAttachment(dir.filePath("notes.md"), dir.filePath("store"));
        QVERIFY(t.error.isEmpty());
        QCOMPARE(t.kind, QStringLiteral("file"));
        QCOMPARE(QFileInfo(t.path).fileName(), QStringLiteral("notes.md"));

        write(dir.filePath("app.bin"), QByteArray("MZ\0\0\x90", 5));
        QVERIFY(!prepareAttachment(dir.filePath("app.bin"), dir.path()).error.isEmpty());
        write(dir.filePath("huge.txt"), QByteArray(300 * 1024, 'a'));
        QVERIFY(prepareAttachment(dir.filePath("huge.txt"), dir.path()).error.contains("@"));
        QVERIFY(!prepareAttachment(dir.path(), dir.path()).error.isEmpty()); // a folder
        QVERIFY(!prepareAttachment(dir.filePath("nope.png"), dir.path()).error.isEmpty()); // gone
    }

    void blocksForTheMessage()
    {
        QTemporaryDir dir;
        const Attachment img = prepareImage(picture(10, 10), "a.png", dir.path());
        const QJsonObject b = attachmentBlock(img);
        QCOMPARE(b["type"].toString(), QStringLiteral("image"));
        QCOMPARE(b["source"].toObject()["media_type"].toString(), QStringLiteral("image/png"));
        // Stored by reference; the data goes in for a request.
        QVERIFY(b["source"].toObject()["data"].toString().isEmpty());
        QCOMPARE(b["skyrix_file"].toString(), img.path);
        QVERIFY(!inlineImage(b)["source"].toObject()["data"].toString().isEmpty());
        QCOMPARE(b["skyrix_mention"].toString().split('\t').value(2), QStringLiteral("image"));
        QCOMPARE(b["skyrix_mention"].toString().split('\t').value(4), QStringLiteral("a.png"));

        write(dir.filePath("n.txt"), "hello");
        const QJsonObject t =
            attachmentBlock(prepareAttachment(dir.filePath("n.txt"), dir.filePath("s")));
        QCOMPARE(t["type"].toString(), QStringLiteral("text"));
        QVERIFY(t["text"].toString().contains("hello"));
        QCOMPARE(t["skyrix_mention"].toString().split('\t').value(2), QStringLiteral("attachment"));

        Attachment gone = img;
        gone.path = dir.filePath("missing.png");
        QVERIFY(attachmentBlock(gone).isEmpty());
        QJsonObject stale = b;
        stale.insert("skyrix_file", dir.filePath("deleted.png"));
        QCOMPARE(inlineImage(stale)["type"].toString(),
                 QStringLiteral("text")); // a note, not an error
        QCOMPARE(attachmentFromVariant(attachmentToVariant(img)).path, img.path);
    }

    void attachmentsComeBackFromAMessage()
    {
        QTemporaryDir dir;
        const Attachment img = prepareImage(picture(12, 8), "a.png", dir.path());
        write(dir.filePath("n.txt"), "hello");
        const Attachment file = prepareAttachment(dir.filePath("n.txt"), dir.filePath("s"));
        const QJsonObject imageBlock = attachmentBlock(img);
        QJsonArray content{QJsonObject{{"type", "text"}, {"text", "look"}}, imageBlock,
                           attachmentBlock(file),
                           // an @mention of a project file is not an attachment
                           QJsonObject{{"type", "text"},
                                       {"text", "<file>x</file>"},
                                       {"skyrix_mention", "src/x.cpp\t\tfile\t\tx.cpp"}}};
        QJsonObject stale = imageBlock;
        stale.insert("skyrix_mention", dir.filePath("deleted.png") + "\t\timage\t\tdeleted.png");
        content.append(stale); // its copy is gone
        const QVariantList back = attachmentsOfMessage(content);
        QCOMPARE(back.size(), 2);
        const QVariantMap p = back[0].toMap();
        QCOMPARE(p["path"].toString(), img.path);
        QCOMPARE(p["name"].toString(), QStringLiteral("a.png"));
        QCOMPARE(p["kind"].toString(), QStringLiteral("image"));
        QCOMPARE(p["mediaType"].toString(), QStringLiteral("image/png"));
        QCOMPARE(p["width"].toInt(), 12);
        QCOMPARE(p["height"].toInt(), 8);
        const QVariantMap f = back[1].toMap();
        QCOMPARE(f["kind"].toString(), QStringLiteral("file"));
        QCOMPARE(f["name"].toString(), QStringLiteral("n.txt"));
        QCOMPARE(f["path"].toString(), file.path);
    }

    void controllerSortsAndPrepares()
    {
        QTemporaryDir dir;
        const QString root = dir.filePath("project");
        write(root + "/src/main.cpp", "int main() {}\n");
        QVERIFY(picture(20, 20).save(root + "/logo.png"));
        write(dir.filePath("outside.txt"), "x");

        AttachmentsController c(dir.filePath("store"));
        const QVariantMap sorted =
            c.sort({QUrl::fromLocalFile(root + "/src/main.cpp"),
                    QUrl::fromLocalFile(root + "/logo.png"), dir.filePath("outside.txt")},
                   root);
        const QVariantList mentions = sorted["mentions"].toList();
        QCOMPARE(mentions.size(), 1);
        QCOMPARE(mentions[0].toMap()["path"].toString(), QStringLiteral("src/main.cpp"));
        QCOMPARE(sorted["attach"].toList().size(), 2); // the picture and the outside file

        QSignalSpy prepared(&c, &AttachmentsController::prepared);
        QSignalSpy failed(&c, &AttachmentsController::failed);
        const int ticket =
            c.add({QUrl::fromLocalFile(root + "/logo.png"), dir.filePath("none.txt")});
        QTRY_COMPARE(prepared.size(), 1);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(prepared[0][0].toInt(), ticket);
        QCOMPARE(prepared[0][1].toList().size(), 1);
        QCOMPARE(prepared[0][1].toList()[0].toMap()["kind"].toString(), QStringLiteral("image"));
    }

    void pickedElementIsOutlined()
    {
        const QColor accent(0x20, 0x60, 0xF0);
        auto isAccent = [&](const QImage &img, int x, int y) {
            const QColor c = img.pixelColor(x, y);
            return c.blue() > 200 && c.red() < 120 && c.green() < 160;
        };
        auto isWhite = [](const QImage &img, int x, int y) {
            return img.pixelColor(x, y) == QColor(Qt::white);
        };
        // A page of 200×100 CSS px grabbed at twice the size (zoom or a HiDPI screen).
        QImage shot(400, 200, QImage::Format_ARGB32);
        shot.fill(Qt::white);
        const QImage out = outlineElement(shot, QRectF(50, 25, 40, 20), QSizeF(200, 100), accent);
        QCOMPARE(out.size(), shot.size());
        // The element is at 100,50 100×40 in the picture: the line runs just outside it.
        QVERIFY(isAccent(out, 96, 70));  // left
        QVERIFY(isAccent(out, 184, 70)); // right
        QVERIFY(isAccent(out, 140, 46)); // top
        QVERIFY(isAccent(out, 140, 94)); // bottom
        QVERIFY(isWhite(out, 101, 70));  // the element's edge stays visible
        QVERIFY(isWhite(out, 140, 70));  // and its inside
        QVERIFY(isWhite(out, 20, 20));   // the rest of the page too
        QVERIFY(!isAccent(out, 90, 70)); // nothing further out

        // A HiDPI grab (it carries the screen's ratio): the same pixels get the outline.
        QImage hidpi = shot;
        hidpi.setDevicePixelRatio(2);
        const QImage outHi =
            outlineElement(hidpi, QRectF(50, 25, 40, 20), QSizeF(200, 100), accent);
        QVERIFY(isAccent(outHi, 96, 70));
        QVERIFY(isAccent(outHi, 184, 70));
        QVERIFY(isWhite(outHi, 140, 70));

        // Larger than the visible part: the outline stays inside the picture.
        const QImage big =
            outlineElement(shot, QRectF(-30, -10, 400, 300), QSizeF(200, 100), accent);
        QVERIFY(isAccent(big, 2, 100));
        QVERIFY(isAccent(big, 397, 100));
        QVERIFY(isAccent(big, 200, 2));
        QVERIFY(isWhite(big, 200, 100));

        // Not on the picture (or nothing to measure by): the picture as it was.
        QCOMPARE(outlineElement(shot, QRectF(300, 300, 10, 10), QSizeF(200, 100), accent), shot);
        QCOMPARE(outlineElement(shot, QRectF(10, 10, 10, 10), QSizeF(), accent), shot);

        // Through the controller: stored as a picture attachment; no picture, no ticket.
        QTemporaryDir dir;
        AttachmentsController c(dir.filePath("store"));
        QCOMPARE(
            c.addPickedElement(QVariant(), QRectF(1, 1, 5, 5), QSizeF(200, 100), accent, "x.png"),
            -1);
        QSignalSpy prepared(&c, &AttachmentsController::prepared);
        const int ticket = c.addPickedElement(QVariant::fromValue(shot), QRectF(50, 25, 40, 20),
                                              QSizeF(200, 100), accent, "Element button.png");
        QVERIFY(ticket > 0);
        QTRY_COMPARE(prepared.size(), 1);
        QCOMPARE(prepared[0][0].toInt(), ticket);
        const QVariantMap item = prepared[0][1].toList().value(0).toMap();
        QCOMPARE(item["kind"].toString(), QStringLiteral("image"));
        QCOMPARE(item["name"].toString(), QStringLiteral("Element button.png"));
        const QImage stored(item["path"].toString());
        QCOMPARE(stored.size(), shot.size());
        QVERIFY(isAccent(stored, 96, 70));
    }

    void providersGetPictures()
    {
        const QJsonObject o =
            openai::buildBody(requestWithPicture(), openai::compatOptionsFor("openai"));
        const QJsonArray parts = o["messages"].toArray().last().toObject()["content"].toArray();
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts[0].toObject()["text"].toString(), QStringLiteral("what is this?"));
        QCOMPARE(parts[1].toObject()["image_url"].toObject()["url"].toString(),
                 QStringLiteral("data:image/png;base64,AAAA"));

        const QJsonObject g = gemini::buildBody(requestWithPicture(), ModelInfo{});
        const QJsonArray gp = g["contents"].toArray().last().toObject()["parts"].toArray();
        QCOMPARE(gp.size(), 2);
        QCOMPARE(gp[1].toObject()["inlineData"].toObject()["mimeType"].toString(),
                 QStringLiteral("image/png"));
    }

    void blindModelsGetANote()
    {
        int replaced = -1;
        const QJsonArray out = withoutPictures(requestWithPicture().messages, &replaced);
        QCOMPARE(replaced, 1);
        const QJsonArray c = out[0].toObject()["content"].toArray();
        QCOMPARE(c[0].toObject()["text"].toString(), QStringLiteral("what is this?"));
        QCOMPARE(c[1].toObject()["type"].toString(), QStringLiteral("text"));
        QVERIFY(c[1].toObject()["text"].toString().contains("cannot see pictures"));

        // Providers that report it: OpenRouter's input modalities, Mistral's capabilities.
        ProviderSpec router;
        router.id = "openrouter";
        const QJsonObject page{
            {"data",
             QJsonArray{
                 QJsonObject{
                     {"id", "deepseek/deepseek-chat"},
                     {"architecture", QJsonObject{{"input_modalities", QJsonArray{"text"}}}}},
                 QJsonObject{{"id", "openai/gpt-4o"},
                             {"architecture",
                              QJsonObject{{"input_modalities", QJsonArray{"text", "image"}}}}}}}};
        QString next;
        const QList<ModelInfo> models = parseModels(router, page, &next);
        QCOMPARE(models.size(), 2);
        QVERIFY(models[0].visionKnown && !models[0].supportsVision);
        QVERIFY(models[1].visionKnown && models[1].supportsVision);
        QVERIFY(modelFromJson(modelToJson(models[0])).visionKnown);
    }

    void historyAndEstimates()
    {
        MessageRecord m;
        m.role = "user";
        m.content = requestWithPicture().messages[0].toObject()["content"].toArray();
        QJsonObject pic = m.content[1].toObject();
        pic.insert("skyrix_mention", "C:/data/attachments/abc.png\t\timage\t\tshot.png");
        pic.insert("source", QJsonObject{{"type", "base64"},
                                         {"media_type", "image/png"},
                                         {"data", QString(400000, 'A')}});
        m.content[1] = pic;
        // API sources get the picture, without Skyrix keys.
        const QJsonArray api = SessionManager::buildHistory({m}, "anthropic");
        const QJsonObject block = api[0].toObject()["content"].toArray()[1].toObject();
        QCOMPARE(block["type"].toString(), QStringLiteral("image"));
        QVERIFY(!block.contains("skyrix_mention"));
        // Claude Code gets the path: it reads pictures itself.
        const QJsonArray cli = SessionManager::buildHistory({m}, "claude-subscription");
        QCOMPARE(cli[0].toObject()["content"].toArray()[1].toObject()["text"].toString(),
                 QStringLiteral("[Attached image: C:/data/attachments/abc.png]"));
        // A picture counts as what the API charges, not its 400 kB of base64.
        QVERIFY(SessionManager::estimateTokens(api, {}) < kImageTokenEstimate + 500);
    }

    void toolResultPictures()
    {
        // A tool (an MCP server's screenshot) returned a picture: stored by reference.
        QTemporaryDir dir;
        const Attachment a = prepareImage(picture(40, 30), "shot.png", dir.path());
        QVERIFY(a.error.isEmpty());
        const QJsonObject ref = toolImageBlock(a);
        QVERIFY(ref["source"].toObject()["data"].toString().isEmpty());
        MessageRecord call;
        call.role = "assistant";
        call.content = QJsonArray{QJsonObject{{"type", "tool_use"},
                                              {"id", "t1"},
                                              {"name", "mcp__web__shot"},
                                              {"input", QJsonObject()}}};
        MessageRecord result;
        result.role = "user";
        result.content = QJsonArray{QJsonObject{
            {"type", "tool_result"},
            {"tool_use_id", "t1"},
            {"skyrix_meta", "done"},
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "taken"}}, ref}}}};

        // API sources: the data is filled in, no Skyrix keys inside the result either.
        const QJsonArray api = SessionManager::buildHistory({call, result}, "anthropic");
        const QJsonObject tr = api[1].toObject()["content"].toArray()[0].toObject();
        QVERIFY(!tr.contains("skyrix_meta"));
        const QJsonObject img = tr["content"].toArray()[1].toObject();
        QCOMPARE(img["type"].toString(), QStringLiteral("image"));
        QVERIFY(!img.contains("skyrix_file"));
        QVERIFY(!img["source"].toObject()["data"].toString().isEmpty());
        QCOMPARE(toolResultText(tr["content"]), QStringLiteral("taken"));
        QVERIFY(SessionManager::estimateTokens(api, {}) < kImageTokenEstimate + 500);
        // Claude Code reads it by path.
        const QJsonArray cli = SessionManager::buildHistory({call, result}, "claude-subscription");
        QCOMPARE(cli[1]
                     .toObject()["content"]
                     .toArray()[0]
                     .toObject()["content"]
                     .toArray()[1]
                     .toObject()["text"]
                     .toString(),
                 QStringLiteral("[Image from the tool: %1]").arg(a.path));
        // A model without sight gets a note there.
        int replaced = 0;
        const QJsonArray blind = withoutPictures(api, &replaced);
        QCOMPARE(replaced, 1);
        QVERIFY(blind[1]
                    .toObject()["content"]
                    .toArray()[0]
                    .toObject()["content"]
                    .toArray()[1]
                    .toObject()["text"]
                    .toString()
                    .contains("cannot see"));

        ChatRequest req;
        req.model = "m";
        req.messages = api;
        const QString url =
            QStringLiteral("data:image/png;base64,") + img["source"].toObject()["data"].toString();
        // Chat Completions: the tool message holds the text, the picture follows.
        const QJsonArray cc =
            openai::buildBody(req, openai::compatOptionsFor("openai"))["messages"].toArray();
        QCOMPARE(cc[1].toObject()["role"].toString(), QStringLiteral("tool"));
        QCOMPARE(cc[1].toObject()["content"].toString(), QStringLiteral("taken"));
        QCOMPARE(cc[2].toObject()["role"].toString(), QStringLiteral("user"));
        const QJsonArray ccParts = cc[2].toObject()["content"].toArray();
        QCOMPARE(ccParts.size(), 2);
        QCOMPARE(ccParts[1].toObject()["image_url"].toObject()["url"].toString(), url);
        // Responses: the same, an input_image after the function_call_output.
        const QJsonArray in = openai::buildResponsesBody(req, ModelInfo{})["input"].toArray();
        QCOMPARE(in[1].toObject()["type"].toString(), QStringLiteral("function_call_output"));
        QCOMPARE(in[1].toObject()["output"].toString(), QStringLiteral("taken"));
        const QJsonArray rParts = in[2].toObject()["content"].toArray();
        QCOMPARE(rParts[1].toObject()["type"].toString(), QStringLiteral("input_image"));
        QCOMPARE(rParts[1].toObject()["image_url"].toString(), url);
        // Gemini: the function response, then the picture, in one turn.
        const QJsonArray gp = gemini::buildBody(req, ModelInfo{})["contents"]
                                  .toArray()[1]
                                  .toObject()["parts"]
                                  .toArray();
        QCOMPARE(gp.size(), 2);
        QVERIFY(gp[0].toObject().contains("functionResponse"));
        QCOMPARE(gp[1].toObject()["inlineData"].toObject()["mimeType"].toString(),
                 QStringLiteral("image/png"));
    }
};

QTEST_MAIN(TestAttachments)
#include "test_attachments.moc"
