#include "Http/HttpNetwork.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <thread>

static bool insensetiveSearching(char first, char second);

static std::optional<std::string_view> getHeaderValue(std::string_view::const_iterator startHeader, size_t headerSize, std::string_view http);

class ReadOnlyContainerWrapper : public web::utility::ContainerWrapper
{
public:
	ReadOnlyContainerWrapper(char* data, int size);

	~ReadOnlyContainerWrapper() = default;
};

namespace web::http
{
	HttpNetwork::HttpNetwork() :
		largeBodySizeThreshold(0)
	{

	}

	HttpNetwork::HttpNetwork(HttpNetwork&& other) noexcept
	{
		(*this) = std::move(other);
	}

	HttpNetwork& HttpNetwork::operator =(HttpNetwork&& other) noexcept
	{
		clientSocket = other.clientSocket;
		buffers = std::move(other.buffers);

		largeBodyHandler = std::move(other.largeBodyHandler);
		largeBodySizeThreshold = other.largeBodySizeThreshold;

		other.clientSocket = INVALID_SOCKET;

		return *this;
	}

	void HttpNetwork::setLargeBodySizeThreshold(size_t largeBodySizeThreshold)
	{
		this->largeBodySizeThreshold = largeBodySizeThreshold;
	}

	int HttpNetwork::sendData(const utility::ContainerWrapper& data, bool& endOfStream, int flags)
	{
		return this->sendRawData(data.data(), static_cast<int>(data.size()), endOfStream, flags);
	}

	int HttpNetwork::sendRawData(const char* data, int size, bool& endOfStream, int flags)
	{
		return Network::sendBytes(data, size, endOfStream, flags);
	}

	int HttpNetwork::receiveData(utility::ContainerWrapper& data, bool& endOfStream, int flags)
	{
		int totalSize = 0;
		int lastPacket = 0;
		int64_t bodySize = -1;
		bool isFindEnd = false;
		bool chunked = false;
		bool largeBodyDetected = false;

		endOfStream = false;

		if (data.size() < averageHTTPRequestSize)
		{
			data.resize(averageHTTPRequestSize);
		}

		if (largeBodyHandler)
		{
			LargeBodyHandler::WaitBehavior behavior = largeBodyHandler->getWaitBehavior();

			switch (behavior)
			{
			case web::LargeBodyHandler::WaitBehavior::wait:
				while (largeBodyHandler->isRunning())
				{
					std::this_thread::sleep_for(1s);
				}

				break;

			case web::LargeBodyHandler::WaitBehavior::exit:
				if (largeBodyHandler->isRunning())
				{
					return 0;
				}

				break;

			default:
				return 0;
			}
		}

		while (!isFindEnd)
		{
			if (totalSize >= data.size() - thresholdSize)
			{
				data.resize(data.size() * 2);
			}

			lastPacket = this->receiveBytes(data.data() + totalSize, static_cast<int>(data.size()) - totalSize, endOfStream, flags);

			if (endOfStream)
			{
				break;
			}

			if (!lastPacket)
			{
				continue;
			}

			totalSize += lastPacket;
			std::string_view http(data.data(), totalSize);

			if (bodySize == -1 && !chunked)
			{
				std::string_view::const_iterator contentLength = std::search
				(
					http.begin(), http.end(),
					contentLengthHeader.begin(), contentLengthHeader.end(),
					insensetiveSearching
				);

				if (contentLength != http.end())
				{
					if (std::optional<std::string_view> contentLengthValue = getHeaderValue(contentLength, contentLengthHeader.size(), http))
					{
						std::from_chars(contentLengthValue->data(), contentLengthValue->data() + contentLengthValue->size(), bodySize);

						if (largeBodyHandler && bodySize >= static_cast<int64_t>(largeBodySizeThreshold))
						{
							largeBodyDetected = true;
						}
						else if (static_cast<size_t>(totalSize) + static_cast<size_t>(bodySize) > data.size())
						{
							data.resize(static_cast<size_t>(totalSize) + static_cast<size_t>(bodySize));

							http = std::string_view(data.data(), totalSize);
						}
					}
				}
				else
				{
					std::string_view::const_iterator transferEncoding = std::search
					(
						http.begin(), http.end(),
						transferEncodingHeader.begin(), transferEncodingHeader.end(),
						insensetiveSearching
					);

					if (transferEncoding != http.end())
					{
						if (std::optional<std::string_view> transferEncodingValue = getHeaderValue(transferEncoding, transferEncodingHeader.size(), http))
						{
							chunked = std::equal
							(
								transferEncodingValue->begin(), transferEncodingValue->end(),
								transferEncodingChunked.begin(), transferEncodingChunked.end(),
								insensetiveSearching
							);
						}
					}
				}
			}

			if (bodySize != -1)
			{
				size_t position = http.find(web::HttpParser::crlfcrlf);

				if (position != std::string_view::npos)
				{
					position += web::HttpParser::crlfcrlf.size();

					if (largeBodyDetected)
					{
						std::string bodyData(data.data() + position, totalSize - position);

						std::memset(data.data() + position, 0, bodyData.size());

						largeBodyHandler->run(data, bodyData);

						bodySize -= bodyData.size();
						totalSize -= static_cast<int>(bodyData.size());

						isFindEnd = true;
						largeBodyDetected = false;
					}
					else
					{
						isFindEnd = totalSize - position == bodySize;
					}
				}
			}
			else if (http.ends_with(web::HttpParser::crlfcrlf))
			{
				if (chunked)
				{
					using namespace std::string_literals;

					isFindEnd = http.ends_with("0"s.append(web::HttpParser::crlfcrlf));
				}
				else if (bodySize != -1)
				{
					isFindEnd = (bodySize > 0 && http.find(web::HttpParser::crlfcrlf) != http.rfind(web::HttpParser::crlfcrlf)) ||
						(!bodySize && http.find(web::HttpParser::crlfcrlf) != std::string_view::npos);
				}
				else
				{
					isFindEnd = http.find(web::HttpParser::crlfcrlf) != std::string_view::npos;
				}
			}
		}

		if (largeBodyDetected)
		{
			largeBodyHandler->run(data);
		}

		data.resize(totalSize);

		return totalSize;
	}

	int HttpNetwork::receiveRawData(char* data, int size, bool& endOfStream, int flags)
	{
		ReadOnlyContainerWrapper wrapper(data, size);

		return this->receiveData(wrapper, endOfStream, flags);
	}
}

bool insensetiveSearching(char first, char second)
{
	return std::tolower(static_cast<uint8_t>(first)) == std::tolower(static_cast<uint8_t>(second));
}

std::optional<std::string_view> getHeaderValue(std::string_view::const_iterator startHeader, size_t headerSize, std::string_view http)
{
	size_t offset = std::distance(http.begin(), startHeader);

	if (http.find(web::constants::crlf, offset) == std::string_view::npos)
	{
		return std::nullopt;
	}

	size_t headerValuePosition = offset + headerSize + web::constants::crlf.size();
	size_t valueSize = http.find(web::constants::crlf, offset) - headerValuePosition;
	std::string_view value = http.substr(headerValuePosition, valueSize);
	size_t leadingSpaces = 0;
	
	while (std::isspace(value[leadingSpaces]))
	{
		leadingSpaces++;
	}

	if (leadingSpaces)
	{
		return value.substr(leadingSpaces);
	}

	return value;
}

ReadOnlyContainerWrapper::ReadOnlyContainerWrapper(char* data, int size) :
	ContainerWrapper
	(
		[data]() -> char*
		{
			return data;
		},
		[data]() -> const char*
		{
			return data;
		},
		[size]() -> size_t
		{
			return size;
		},
		[size](size_t newSize)
		{
			if (newSize > size)
			{
				throw std::runtime_error("Can't resize ReadOnlyContainerWrapper");
			}
		},
		[data, size](size_t index) -> char&
		{
			return data[index];
		}
	)
{

}
