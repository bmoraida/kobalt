#include "sync/storyteller.h"
#include "check.h"
#include <QCoreApplication>
#include <QJsonDocument>

using namespace kobalt::kosync;

// Checks Storyteller capability detection and progress response compatibility.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto info = storyteller::parseServerPublicInfo(
            R"({"id":"storyteller","capabilities":["progress-sync","progress-sync/v3"]})");
    require(info.progressSync && info.progressSyncV3, "Storyteller v3 capability was missed");
    require(!storyteller::parseServerPublicInfo("not json").progressSyncV3,
            "Invalid server information advertised v3");
    const auto books =
            QJsonDocument::fromJson(
                    R"([{"uuid":"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa","title":"Book","ebook":{"filepath":"book.epub"}},{"uuid":"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb","title":"Book","ebook":{"filepath":"book.epub"}}])")
                    .array();
    storyteller::BookQuery query;
    query.title = QStringLiteral("Book");
    query.filename = QStringLiteral("book.epub");
    const auto match = storyteller::matchBook(books, query);
    require(match.ambiguous && !match.found,
            "Equally matching Storyteller editions must not be selected automatically");
    Progress source;
    source.position = QStringLiteral("/body/DocFragment[2]/body/p[3]");
    source.percentage = 0.42;
    source.modifiedMilliseconds = 1730000000123;
    const auto payload = storyteller::buildProgressPayload(source, "Book", "device-id", "Kindle");
    Progress decoded;
    QString error;
    require(storyteller::parseProgressResponse(
                    200, QJsonDocument(payload).toJson(QJsonDocument::Compact), &decoded, &error),
            "A Storyteller progress payload could not be read");
    require(decoded.found && decoded.position == source.position
                    && decoded.modifiedMilliseconds == source.modifiedMilliseconds,
            "Storyteller progress lost its position or timestamp");
    require(storyteller::parseProgressResponse(404, R"({"message":"No progression found"})",
                                               &decoded, &error)
                    && !decoded.found,
            "A book without Storyteller progress was not recognized");
    return 0;
}
