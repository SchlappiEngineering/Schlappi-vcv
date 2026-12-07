// MetaModule implementation of Nibbler: base-rate DSP instead of oversampling.
// Built by metamodule/CMakeLists.txt.
// The VCV Rack build uses ../nibbler.cpp, unchanged.

#include "../plugin.hpp"
#include "../widgets/schlappi_widgets.hpp"
#include <array>
#include <cmath>

#ifdef METAMODULE
#define NIBBLER_UPSAMPLE_RATIO 8
#define NIBBLER_UPSAMPLE_QUALITY 2
#else
#define NIBBLER_UPSAMPLE_RATIO 16
#define NIBBLER_UPSAMPLE_QUALITY 4
#endif
#define NIBBLER_NUM_BITS 4

struct BiquadLP {
    BiquadLP() : s1(0), s2(0), b0(0), b1(0), b2(0), a1(0), a2(0) {}
    void setCoeffs(float fc, float Q, float fs) {
        float w0    = 2.f * (float)M_PI * fc / fs;
        float cw    = std::cos(w0);
        float alpha = std::sin(w0) / (2.f * Q);
        float ia0   = 1.f / (1.f + alpha);
        b0 =  (1.f - cw) * 0.5f * ia0;
        b1 =  (1.f - cw) * ia0;
        b2 =  b0;
        a1 = -2.f * cw * ia0;
        a2 =  (1.f - alpha) * ia0;
    }
    float process(float x) {
        float y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        return y;
    }
    float s1, s2, b0, b1, b2, a1, a2;
};

// 4th-order Butterworth LP: two cascaded biquads with the correct Q factors
// Q1=0.5412, Q2=1.3066 give maximally flat Butterworth response
struct FourPoleButterworthLP {
    void setCutoff(float fc, float fs) {
        stage1.setCoeffs(fc, 0.5412f, fs);
        stage2.setCoeffs(fc, 1.3066f, fs);
    }
    float process(float x) { return stage2.process(stage1.process(x)); }
    BiquadLP stage1, stage2;
};

struct NibbleRegister {
    unsigned char heldValue;
    NibbleRegister() : heldValue(0) {}
    unsigned char process(unsigned char input, bool shift, bool shiftData, bool clock, bool reset) {
        if (clock) {
            heldValue = input & 15;
            heldValue <<= shift ? 1 : 0;
            heldValue += shift && shiftData ? 1 : 0;
        }
        if (reset) {
            heldValue = 0;
        }
        return heldValue;
    }
};

struct Nibbler : Module {
	enum ParamId {
		ADD_8_PARAM,
		OFFSET_1_PARAM,
		RESET_PARAM,
		ADD_4_PARAM,
		OFFSET_2_PARAM,
		SUBTRACT_ADD_PARAM,
		ASYNC_SYNC_PARAM,
		ADD_2_PARAM,
		ADD_1_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CARRY_IN_INPUT,
		GATE_8_INPUT,
		CLOCK_INPUT,
		SHIFT_INPUT,
		GATE_4_INPUT,
		RESET_INPUT,
		SHIFT_DATA_INPUT,
		GATE_2_INPUT,
		SUB_INPUT,
		DATA_XOR_INPUT,
		GATE_1_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		OFFSET_STEP_OUTPUT,
		STEP_OUTPUT,
		CARRY_OUTPUT,
		OUT_8_OUTPUT,
		OUT_4_OUTPUT,
		OUT_2_OUTPUT,
		OUT_1_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		OFFSET_STEP_LIGHT,
		STEP_LIGHT,
		CARRY_LIGHT,
		CARRY_IN_LIGHT,
		GATE_8_LIGHT,
		OUT_8_LIGHT,
		CLOCK_LIGHT,
		SHIFT_LIGHT,
		GATE_4_LIGHT,
		OUT_4_LIGHT,
		RESET_LIGHT,
		OUT_2_LIGHT,
		SHIFT_DATA_LIGHT,
		GATE_2_LIGHT,
		SUB_LIGHT,
		DATA_XOR_LIGHT,
		GATE_1_LIGHT,
		OUT_1_LIGHT,
		LIGHTS_LEN
	};

    dsp::SchmittTrigger clockTrig, resetTrig, shiftTrig, shiftDataTrig, xorTrig;
    dsp::SchmittTrigger subtractTrig, carryInTrig;
    std::array<dsp::SchmittTrigger, NIBBLER_NUM_BITS> gateTrig;
    std::array<FourPoleButterworthLP, NIBBLER_NUM_BITS + 1> bitLP;
    FourPoleButterworthLP stepLP, offsetStepLP;
    unsigned char inputByte = 0;
    unsigned char accumulatorOutByte = 0;

    const std::array<InputId, NIBBLER_NUM_BITS> gateInputIds {
        GATE_1_INPUT, GATE_2_INPUT, GATE_4_INPUT, GATE_8_INPUT
    };
    const std::array<LightId, NIBBLER_NUM_BITS> gateLightIds {
        GATE_1_LIGHT, GATE_2_LIGHT, GATE_4_LIGHT, GATE_8_LIGHT
    };
    const std::array<ParamId, NIBBLER_NUM_BITS> addParamIds {
        ADD_1_PARAM, ADD_2_PARAM, ADD_4_PARAM, ADD_8_PARAM
    };
    const std::array<OutputId, NIBBLER_NUM_BITS + 1> outputBitIds {
        OUT_1_OUTPUT, OUT_2_OUTPUT, OUT_4_OUTPUT, OUT_8_OUTPUT, CARRY_OUTPUT
    };
    const std::array<LightId, NIBBLER_NUM_BITS + 1> outputLightIds {
        OUT_1_LIGHT, OUT_2_LIGHT, OUT_4_LIGHT, OUT_8_LIGHT, CARRY_LIGHT
    };

    float out8;

    NibbleRegister nibbleRegister;
    int lightDivider = 0;
    static constexpr int LIGHT_DIVIDER = 256;

	Nibbler() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(ADD_8_PARAM, 0.f, 1.f, 0.f, "Add 8");
		configParam(OFFSET_1_PARAM, 0.f, 1.f, 0.f, "Offset 1");
		configParam(RESET_PARAM, 0.f, 1.f, 0.f, "Reset");
		configParam(ADD_4_PARAM, 0.f, 1.f, 0.f, "Add 4");
		configParam(OFFSET_2_PARAM, 0.f, 1.f, 0.f, "Offset 2");
		configParam(SUBTRACT_ADD_PARAM, 0.f, 1.f, 0.f, "Subtract/Add");
		configParam(ASYNC_SYNC_PARAM, 0.f, 1.f, 0.f, "Async/Sync");
		configParam(ADD_2_PARAM, 0.f, 1.f, 0.f, "Add 2");
		configParam(ADD_1_PARAM, 0.f, 1.f, 0.f, "Add 1");
		configInput(CARRY_IN_INPUT, "Carry in");
		configInput(GATE_8_INPUT, "Gate bit 8");
		configInput(CLOCK_INPUT, "Clock");
		configInput(SHIFT_INPUT, "Shift");
		configInput(GATE_4_INPUT, "Gate bit 4");
		configInput(RESET_INPUT, "Reset");
		configInput(SHIFT_DATA_INPUT, "Shift data");
		configInput(GATE_2_INPUT, "Gate bit 2");
		configInput(SUB_INPUT, "Subtract toggle");
		configInput(DATA_XOR_INPUT, "Data Xor");
		configInput(GATE_1_INPUT, "Gate bit 1");
		configOutput(OFFSET_STEP_OUTPUT, "Offset step");
		configOutput(STEP_OUTPUT, "Step");
		configOutput(CARRY_OUTPUT, "Carry bit");
		configOutput(OUT_8_OUTPUT, "Bit 8");
		configOutput(OUT_4_OUTPUT, "Bit 4");
		configOutput(OUT_2_OUTPUT, "Bit 2");
		configOutput(OUT_1_OUTPUT, "Bit 1");

        out8 = 0;

    }

    void onSampleRateChange(const SampleRateChangeEvent& e) override {
        float fc = e.sampleRate / 3.f;  // ~16 kHz @ 48 kHz; scales with SR for anti-alias
        for (auto& f : bitLP) f.setCutoff(fc, e.sampleRate);
        stepLP.setCutoff(fc, e.sampleRate);
        offsetStepLP.setCutoff(fc, e.sampleRate);
    }

    void computeInputBytes(bool updateLights, float lightDeltaTime) {
        inputByte = 0;

        for (auto b = 0; b < NIBBLER_NUM_BITS; ++b) {
            if (inputs[gateInputIds[b]].isConnected()) {
                gateTrig[b].process(inputs[gateInputIds[b]].getVoltage(), 0.1f, 1.0f);
                inputByte += (gateTrig[b].isHigh() ? 1 : 0) << b;
                if (updateLights) lights[gateLightIds[b]].setBrightnessSmooth(gateTrig[b].isHigh(), lightDeltaTime);
            } else if (updateLights) {
                lights[gateLightIds[b]].setBrightnessSmooth(0.f, lightDeltaTime);
            }
        }

        if (inputs[CARRY_IN_INPUT].isConnected()) {
            carryInTrig.process(inputs[CARRY_IN_INPUT].getVoltage(), 0.1f, 1.0f);
            inputByte += carryInTrig.isHigh() ? 1 : 0;
            if (updateLights) lights[CARRY_IN_LIGHT].setBrightnessSmooth(carryInTrig.isHigh(), lightDeltaTime);
        } else if (updateLights) {
            lights[CARRY_IN_LIGHT].setBrightnessSmooth(0.f, lightDeltaTime);
        }

        unsigned char add = 0;
        add += (params[ADD_1_PARAM].getValue() > 0.5f) ? 1 : 0;
        add += (params[ADD_2_PARAM].getValue() > 0.5f) ? 2 : 0;
        add += (params[ADD_4_PARAM].getValue() > 0.5f) ? 4 : 0;
        add += (params[ADD_8_PARAM].getValue() > 0.5f) ? 8 : 0;
        inputByte += add;

        bool subtractSwitch = (params[SUBTRACT_ADD_PARAM].getValue() > 0.5f);
        if (inputs[SUB_INPUT].isConnected()) {
            subtractTrig.process(inputs[SUB_INPUT].getVoltage(), 0.1f, 1.f);
            if (subtractSwitch != subtractTrig.isHigh()) {
                inputByte = 16 - (inputByte & 15);
            }
            if (updateLights) lights[SUB_LIGHT].setBrightnessSmooth((subtractSwitch != subtractTrig.isHigh()) ? 1.f : 0.f, lightDeltaTime);
        } else {
            if (subtractSwitch) {
                inputByte = 16 - (inputByte & 15);
            }
            if (updateLights) lights[SUB_LIGHT].setBrightnessSmooth(subtractSwitch ? 1.f : 0.f, lightDeltaTime);
        }
    }

	void process(const ProcessArgs& args) override {
#if defined(METAMODULE) && defined(__arm__)
        { uint32_t fpscr; asm volatile("vmrs %0, fpscr" : "=r"(fpscr)); fpscr |= (1u << 24); asm volatile("vmsr fpscr, %0" : : "r"(fpscr)); }
#endif
        const bool updateLights = (++lightDivider >= LIGHT_DIVIDER);
        if (updateLights) lightDivider = 0;
        const float lightDeltaTime = args.sampleTime * LIGHT_DIVIDER;

        computeInputBytes(updateLights, lightDeltaTime);

        /* Base-rate path: no upsampling */
        const bool resetConnected = inputs[RESET_INPUT].isConnected();
        const bool shiftConnected = inputs[SHIFT_INPUT].isConnected();
        const bool xorConnected   = inputs[DATA_XOR_INPUT].isConnected();

        bool resetButtonDown = params[RESET_PARAM].getValue() > 0.5f;
        if (updateLights) lights[RESET_LIGHT].setBrightnessSmooth(resetButtonDown, lightDeltaTime);

        bool async = (params[ASYNC_SYNC_PARAM].getValue() > 0.5f) || !inputs[CLOCK_INPUT].isConnected();

        inputByte += nibbleRegister.heldValue;

        shiftDataTrig.process(
            inputs[SHIFT_DATA_INPUT].isConnected()
            ? inputs[SHIFT_DATA_INPUT].getVoltage()
            : out8);

        bool hiXor = false;
        if (xorConnected) {
            xorTrig.process(inputs[DATA_XOR_INPUT].getVoltage(), 0.1f, 1.f);
            hiXor = xorTrig.isHigh();
        }

        bool hiShift = false;
        if (shiftConnected) {
            hiShift = shiftTrig.process(inputs[SHIFT_INPUT].getVoltage(), 0.1f, 1.f);
        }
        bool hiClock = clockTrig.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, 1.f);
        hiClock = async ? (hiClock || hiShift) : hiClock;

        // Preserve original float vs bool comparison for XOR when shift data is not connected
        auto s1 = inputs[SHIFT_DATA_INPUT].isConnected() ? (float)shiftDataTrig.isHigh() : out8;
        bool shiftDataInput = (s1 != (float)hiXor);

        bool hiReset = false;
        if (resetConnected) {
            resetTrig.process(inputs[RESET_INPUT].getVoltage(), 0.1f, 1.f);
            hiReset = resetTrig.isHigh();
        }

        nibbleRegister.process(inputByte,
                               shiftConnected ? shiftTrig.isHigh() : false,
                               shiftDataInput,
                               hiClock,
                               (hiReset || resetButtonDown));

        accumulatorOutByte = async
            ? inputByte
            : (nibbleRegister.heldValue | (inputByte & 16));

        if (updateLights) {
            lights[CLOCK_LIGHT].setBrightnessSmooth(clockTrig.isHigh(), lightDeltaTime);
            lights[SHIFT_LIGHT].setBrightnessSmooth(shiftConnected ? shiftTrig.isHigh() : 0.f, lightDeltaTime);
            lights[SHIFT_DATA_LIGHT].setBrightnessSmooth(inputs[SHIFT_DATA_INPUT].isConnected() ? (float)shiftDataTrig.isHigh() : out8 * 0.1f, lightDeltaTime);
            lights[DATA_XOR_LIGHT].setBrightnessSmooth(xorConnected ? xorTrig.isHigh() : 0.f, lightDeltaTime);
        }

        // Bit outputs — 4-pole Butterworth anti-alias filter
        unsigned char outByte = async ? inputByte : accumulatorOutByte;
        for (auto b = 0; b < NIBBLER_NUM_BITS + 1; ++b) {
            float raw = (outByte & (1 << b)) ? 10.f : 0.f;
            if (b == 3) out8 = raw;  // pre-filter for logic feedback
            float outVolt = bitLP[b].process(raw);
            if (updateLights) lights[outputLightIds[b]].setBrightnessSmooth(outVolt * 0.1f, lightDeltaTime);
            outputs[outputBitIds[b]].setVoltage(outVolt);
        }

        // Step outputs — 4-pole Butterworth LP smoothing
        auto s1p = params[OFFSET_1_PARAM].getValue() > 0.5f;
        auto s2p = params[OFFSET_2_PARAM].getValue() > 0.5f;
        unsigned char stepOffset = 0;
        if      ( s1p && !s2p) stepOffset = 4;
        else if (!s1p &&  s2p) stepOffset = 2;
        else if ( s1p &&  s2p) stepOffset = 8;

        float stepRaw       = static_cast<float>(outByte & 15) * (10.f / 15.f);
        float offsetStepRaw = static_cast<float>((outByte + stepOffset) & 15) * (10.f / 15.f);

        float stepOut = stepLP.process(stepRaw);
        outputs[STEP_OUTPUT].setVoltage(stepOut);
        if (updateLights) lights[STEP_LIGHT].setBrightnessSmooth(stepOut * 0.1f, lightDeltaTime);

        float offsetStepOut = offsetStepLP.process(offsetStepRaw);
        outputs[OFFSET_STEP_OUTPUT].setVoltage(offsetStepOut);
        if (updateLights) lights[OFFSET_STEP_LIGHT].setBrightnessSmooth(offsetStepOut * 0.1f, lightDeltaTime);

    }
};

struct NibblerWidget : ModuleWidget {
	NibblerWidget(Nibbler* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/nibbler.svg"),
                             asset::plugin(pluginInstance, "res/nibbler-dark.svg")));

		addChild(createWidget<ThemedScrew>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ThemedScrew>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ThemedScrew>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ThemedScrew>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

        auto buttonLight = createLightCentered<RectangleLight<BlueLight>>(mm2px(Vec(29.56, 24.661)), module, Nibbler::RESET_LIGHT);
        auto buttonCenter = 19.974 * 0.5;
        auto x = 8.737;
        auto y = 1.261;
        auto pos = mm2px(Vec(x - buttonCenter, y - buttonCenter));
        auto w = 2.521;
        auto h  = 4.825;
        auto size = mm2px(Vec(w,h));
        buttonLight->box.pos = mm2px(Vec(29.56, 24.661)) + pos;
        buttonLight->box.size = size;
        addChild(buttonLight);

        addParam(createParamCentered<SchlappiCherryMXBrown>(mm2px(Vec(29.56, 24.661)), module, Nibbler::RESET_PARAM));
        addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(10.494, 16.384)), module, Nibbler::ADD_8_PARAM));
        addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(49.512, 16.384)), module, Nibbler::OFFSET_1_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(10.494, 31.629)), module, Nibbler::ADD_4_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(49.512, 31.629)), module, Nibbler::OFFSET_2_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(23.5, 41.595)), module, Nibbler::SUBTRACT_ADD_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(36.506, 41.595)), module, Nibbler::ASYNC_SYNC_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(10.494, 46.831)), module, Nibbler::ADD_2_PARAM));
		addParam(createParamCentered<SchlappiToggleVertical2pos>(mm2px(Vec(10.494, 62.075)), module, Nibbler::ADD_1_PARAM));

		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(23.5, 72.674)), module, Nibbler::CARRY_IN_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(36.506, 72.674)), module, Nibbler::GATE_8_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(10.515, 85.681)), module, Nibbler::CLOCK_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(23.5, 85.681)), module, Nibbler::SHIFT_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(36.506, 85.681)), module, Nibbler::GATE_4_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(10.515, 98.687)), module, Nibbler::RESET_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(23.5, 98.687)), module, Nibbler::SHIFT_DATA_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(36.506, 98.687)), module, Nibbler::GATE_2_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(10.515, 111.693)), module, Nibbler::SUB_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(23.5, 111.693)), module, Nibbler::DATA_XOR_INPUT));
		addInput(createInputCentered<ThemedPJ301MPort>(mm2px(Vec(36.506, 111.693)), module, Nibbler::GATE_1_INPUT));

		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 46.535)), module, Nibbler::OFFSET_STEP_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(36.506, 59.668)), module, Nibbler::STEP_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 59.668)), module, Nibbler::CARRY_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 72.717)), module, Nibbler::OUT_8_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 85.681)), module, Nibbler::OUT_4_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 98.687)), module, Nibbler::OUT_2_OUTPUT));
		addOutput(createOutputCentered<ThemedPJ301MPort>(mm2px(Vec(49.491, 111.693)), module, Nibbler::OUT_1_OUTPUT));

		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.53, 40.666)), module, Nibbler::OFFSET_STEP_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(42.861, 53.503)), module, Nibbler::STEP_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.53, 53.503)), module, Nibbler::CARRY_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(29.855, 66.171)), module, Nibbler::CARRY_IN_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(42.861, 66.171)), module, Nibbler::GATE_8_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.53, 66.171)), module, Nibbler::OUT_8_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(16.849, 79.178)), module, Nibbler::CLOCK_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(29.855, 79.178)), module, Nibbler::SHIFT_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(42.861, 79.178)), module, Nibbler::GATE_4_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.868, 79.178)), module, Nibbler::OUT_4_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(16.849, 92.522)), module, Nibbler::RESET_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.868, 92.184)), module, Nibbler::OUT_2_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(29.855, 92.522)), module, Nibbler::SHIFT_DATA_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(42.861, 92.522)), module, Nibbler::GATE_2_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(16.849, 105.19)), module, Nibbler::SUB_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(29.855, 105.19)), module, Nibbler::DATA_XOR_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(42.861, 105.19)), module, Nibbler::GATE_1_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(55.868, 105.19)), module, Nibbler::OUT_1_LIGHT));
	}
};

Model* modelNibbler = createModel<Nibbler, NibblerWidget>("Nibbler");
