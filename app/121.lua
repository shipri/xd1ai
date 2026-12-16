local NeuralNet = {}


function NeuralNet:new()
    local obj = {
        weights = {}, 
        n = 3, 
        temperature = 1.5, 
        data_file = "data/icons/JpgConverter/buba.ico", 
        max_attempts = 100, 
        temperature_decay = 0.05, 
        response_history = {}, 
        end_marker = "\n" 
    }
    setmetatable(obj, self)
    self.__index = self
    return obj
end


function NeuralNet:load()
    local file = io.open(self.data_file, "r")
    if not file then
        return
    end

    local content = file:read("*a")
    file:close()

    
    local loadedFunction = loadstring and loadstring(content) or load(content)
    if loadedFunction then
        local success, loadedData = pcall(loadedFunction)
        if success and type(loadedData) == "table" then
            self.weights = loadedData
        else
        
        end
    else
        print("Error")
    end
end


function NeuralNet:save()
    local file = io.open(self.data_file, "w")
    if file then
        file:write("return " .. self:serialize(self.weights))
        file:close()
    end
end


function NeuralNet:serialize(tbl)
    local result = "{"
    for key, value in pairs(tbl) do
        result = result .. string.format("[%q]=%s,", key, type(value) == "table" and self:serialize(value) or tostring(value))
    end
    result = result .. "}"
    return result
end

function NeuralNet:train(input)

    
    for i = 1, #input - self.n do
        local gram = input:sub(i, i + self.n - 1)
        local next_char = input:sub(i + self.n, i + self.n)

        if not self.weights[gram] then
            self.weights[gram] = {}
        end

        if not self.weights[gram][next_char] then
            self.weights[gram][next_char] = 0
        end

        self.weights[gram][next_char] = self.weights[gram][next_char] + 1
    end

    
    if #input < self.n then
        for i = 1, #input do
            local gram = input:sub(i, i)
            local next_char = input:sub(i + 1, i + 1)

            if not self.weights[gram] then
                self.weights[gram] = {}
            end

            if not self.weights[gram][next_char] then
                self.weights[gram][next_char] = 0
            end

            self.weights[gram][next_char] = self.weights[gram][next_char] + 1
        end
    end
end



function NeuralNet:normalize_weights(weight_table)
    local total_weight = 0
    for _, weight in pairs(weight_table) do
        total_weight = total_weight + weight
    end
    for char, weight in pairs(weight_table) do
        weight_table[char] = weight / total_weight
    end
end


function NeuralNet:apply_temperature(weight_table, temperature)
    local exp_weights = {}
    local sum_exp_weights = 0

    
    for char, weight in pairs(weight_table) do
        exp_weights[char] = math.exp(weight / temperature)
        sum_exp_weights = sum_exp_weights + exp_weights[char]
    end

    
    for char, weight in pairs(exp_weights) do
        exp_weights[char] = weight / sum_exp_weights
    end

    return exp_weights
end

function NeuralNet:generate(start_str, max_length)
    local result = start_str
    local current_str = start_str

    
    for _ = 1, max_length - #start_str do
        
        local gram = current_str:sub(-self.n)  
        if not self.weights[gram] then break end

        self:normalize_weights(self.weights[gram])  

        
        local adjusted_weights = self:apply_temperature(self.weights[gram], self.temperature)

        
        local next_char = self:choose_next_char(adjusted_weights)
        if not next_char then break end

        
        if next_char == self.end_marker then
            local stop_probability = math.random()  
            if stop_probability > 0.1 then  
                result = result .. next_char
                current_str = current_str:sub(2) .. next_char  
            else
                result = result .. " : - ("
                break  
            end
        else
            result = result .. next_char
            current_str = current_str:sub(2) .. next_char  
        end
    end

    return result
end



function NeuralNet:choose_next_char(weight_table)
    local rand = math.random()
    local cumulative_weight = 0

    for char, weight in pairs(weight_table) do
        cumulative_weight = cumulative_weight + weight
        if rand <= cumulative_weight then
            return char
        end
    end
end



function NeuralNet:adapt_temperature()
    
    self.temperature = math.max(self.temperature - self.temperature_decay, 0.5)
end


local net = NeuralNet:new()
net:load()

function main(input, isTrainOn)

    if (isTrainOn) then
        net:train(input)
    end
    
    local response
    local attempts = 0
    local max_retries = net.max_attempts
    local unique = false

    while attempts < max_retries and not unique do
        
        response = net:generate(input, 2222)
        attempts = attempts + 1

    end

    send_text(response)

    net:save()
end

