#include "assets/lazChunkTable.h"

#include <algorithm>

namespace rasm
{
    namespace
    {
        constexpr uint32_t MIN_LENGTH = 1u << 24; // below it a byte is ready
        constexpr uint32_t PROBABILITY_BITS = 15;
        constexpr uint32_t MAX_COUNT = 1u << PROBABILITY_BITS;
        constexpr uint32_t BIT_PROBABILITY_BITS = 13;
        constexpr uint32_t BIT_MAX_COUNT = 1u << BIT_PROBABILITY_BITS;
        constexpr uint32_t VALUE_BITS = 32;
        constexpr uint32_t CODED_BITS = 8; // the highest bits of a difference have a model, the lower ones are written as they are

        // How often each symbol came so far, and the start of its part of the interval.
        struct SymbolModel
        {
            std::vector<uint32_t> counts;
            std::vector<uint32_t> starts;
            uint32_t total = 0;
            uint32_t cycle = 0;
            uint32_t untilUpdate = 0;
        };

        struct BitModel
        {
            uint32_t zeros = 1;
            uint32_t total = 2;
            uint32_t zeroProbability = 1u << (BIT_PROBABILITY_BITS - 1);
            uint32_t cycle = 4;
            uint32_t untilUpdate = 4;
        };

        struct Encoder
        {
            std::string bytes;
            uint32_t base = 0;
            uint32_t length = 0xFFFFFFFFu;
        };
    }

    // LASzip's arithmetic coder (A. Said, "Introduction to Arithmetic Coding", HP Labs 2004): its decoder must make the
    // same steps, so every rounding and every update here is LASzip's.
    namespace
    {
        void updateModel(SymbolModel &model)
        {
            model.total += model.cycle;
            if (model.total > MAX_COUNT)
            {
                model.total = 0;
                for (uint32_t &count : model.counts)
                {
                    count = (count + 1) >> 1;
                    model.total += count;
                }
            }
            const uint32_t scale = 0x80000000u / model.total;
            uint32_t sum = 0;
            for (size_t s = 0; s < model.counts.size(); ++s)
            {
                model.starts[s] = (scale * sum) >> (31 - PROBABILITY_BITS);
                sum += model.counts[s];
            }
            const auto symbols = static_cast<uint32_t>(model.counts.size());
            model.cycle = std::min((5 * model.cycle) >> 2, (symbols + 6) << 3);
            model.untilUpdate = model.cycle;
        }

        SymbolModel makeModel(uint32_t symbols)
        {
            SymbolModel model = {.counts = std::vector<uint32_t>(symbols, 1), .starts = std::vector<uint32_t>(symbols), .cycle = symbols};
            updateModel(model);
            model.cycle = (symbols + 6) >> 1;
            model.untilUpdate = model.cycle;
            return model;
        }

        void updateBitModel(BitModel &model)
        {
            model.total += model.cycle;
            if (model.total > BIT_MAX_COUNT)
            {
                model.total = (model.total + 1) >> 1;
                model.zeros = (model.zeros + 1) >> 1;
                if (model.zeros == model.total)
                    ++model.total;
            }
            model.zeroProbability = (model.zeros * (0x80000000u / model.total)) >> (31 - BIT_PROBABILITY_BITS);
            model.cycle = std::min((5 * model.cycle) >> 2, 64u);
            model.untilUpdate = model.cycle;
        }

        // Moves the interval's start, with the carry into the bytes already written.
        void addToBase(Encoder &encoder, uint32_t offset)
        {
            encoder.base += offset;
            if (encoder.base >= offset)
                return;
            size_t at = encoder.bytes.size();
            while (at > 0 && static_cast<uint8_t>(encoder.bytes[at - 1]) == 0xFFu)
                encoder.bytes[--at] = '\0';
            if (at > 0)
                encoder.bytes[at - 1] = static_cast<char>(static_cast<uint8_t>(encoder.bytes[at - 1]) + 1);
        }

        void writeReadyBytes(Encoder &encoder)
        {
            while (encoder.length < MIN_LENGTH)
            {
                encoder.bytes.push_back(static_cast<char>(encoder.base >> 24));
                encoder.base <<= 8;
                encoder.length <<= 8;
            }
        }

        void encodeSymbol(Encoder &encoder, SymbolModel &model, uint32_t symbol)
        {
            const uint32_t unit = encoder.length >> PROBABILITY_BITS;
            const uint32_t start = model.starts[symbol] * unit;
            encoder.length = symbol + 1 == model.starts.size() ? encoder.length - start : model.starts[symbol + 1] * unit - start;
            addToBase(encoder, start);
            writeReadyBytes(encoder);
            ++model.counts[symbol];
            if (--model.untilUpdate == 0)
                updateModel(model);
        }

        void encodeBit(Encoder &encoder, BitModel &model, bool bit)
        {
            const uint32_t zeroLength = model.zeroProbability * (encoder.length >> BIT_PROBABILITY_BITS);
            if (bit)
            {
                encoder.length -= zeroLength;
                addToBase(encoder, zeroLength);
            }
            else
            {
                encoder.length = zeroLength;
                ++model.zeros;
            }
            writeReadyBytes(encoder);
            if (--model.untilUpdate == 0)
                updateBitModel(model);
        }

        void writeBits(Encoder &encoder, uint32_t bits, uint32_t value)
        {
            if (bits > 19)
            {
                writeBits(encoder, 16, value & 0xFFFFu);
                value >>= 16;
                bits -= 16;
            }
            encoder.length >>= bits;
            addToBase(encoder, value * encoder.length);
            writeReadyBytes(encoder);
        }

        void finish(Encoder &encoder)
        {
            const bool wide = encoder.length > 2 * MIN_LENGTH;
            addToBase(encoder, wide ? MIN_LENGTH : MIN_LENGTH >> 1);
            encoder.length = wide ? MIN_LENGTH >> 1 : MIN_LENGTH >> 9;
            writeReadyBytes(encoder);
            encoder.bytes.append(wide ? 3 : 2, '\0'); // the decoder reads ahead
        }

        // The difference to the value before: how many bits it has, then those bits.
        void encodeDifference(Encoder &encoder, SymbolModel &bitCounts, BitModel &single, std::vector<SymbolModel> &values, uint32_t before, uint32_t value)
        {
            const auto difference = static_cast<int64_t>(static_cast<int32_t>(value - before));
            // The least k with -(2^k - 1) <= difference <= 2^k.
            uint32_t bits = 0;
            for (int64_t size = difference <= 0 ? -difference : difference - 1; size != 0; size >>= 1)
                ++bits;
            encodeSymbol(encoder, bitCounts, bits);
            if (bits == 0)
            {
                encodeBit(encoder, single, difference != 0);
                return;
            }
            if (bits == VALUE_BITS) // -2^31 alone
                return;
            const auto rest = static_cast<uint32_t>(difference < 0 ? difference + (int64_t{1} << bits) - 1 : difference - 1);
            const uint32_t low = bits > CODED_BITS ? bits - CODED_BITS : 0;
            encodeSymbol(encoder, values[bits], rest >> low);
            if (low > 0)
                writeBits(encoder, low, rest & ((1u << low) - 1));
        }
    }

    std::string packLazChunkTable(const std::vector<LazChunk> &chunks)
    {
        const uint32_t head[2] = {0, static_cast<uint32_t>(chunks.size())}; // the version, and the chunks
        std::string table(reinterpret_cast<const char *>(head), sizeof(head));
        if (chunks.empty())
            return table;
        SymbolModel pointBits = makeModel(VALUE_BITS + 1);
        SymbolModel byteBits = makeModel(VALUE_BITS + 1);
        BitModel single;
        std::vector<SymbolModel> values(1); // 0 bits is single's
        for (uint32_t bits = 1; bits <= VALUE_BITS; ++bits)
            values.push_back(makeModel(1u << std::min(bits, CODED_BITS)));
        Encoder encoder;
        LazChunk before;
        for (const LazChunk &chunk : chunks)
        {
            encodeDifference(encoder, pointBits, single, values, before.points, chunk.points);
            encodeDifference(encoder, byteBits, single, values, before.bytes, chunk.bytes);
            before = chunk;
        }
        finish(encoder);
        return table + encoder.bytes;
    }
}
